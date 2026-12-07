# Giả lập firmware CH32V003 (rv32ec) trong Unicorn với UART/RCC/SysTick giả, đóng vai AVR_Miner.py
import sys, hashlib, random
from unicorn import *
from unicorn.riscv_const import *

BIN = sys.argv[1]
FLASH, RAM = 0x08000000, 0x20000000

uc = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
uc.mem_map(FLASH, 0x4000); uc.mem_write(FLASH, open(BIN, 'rb').read())
uc.mem_map(RAM, 0x1000)

rcc = {0x00: 0, 0x04: 0, 0x18: 0}
rx, tx = [], bytearray()
flash_actlr = [None]
log = {"latency_before_pll_switch": None, "cnt": 0}

def rcc_r(uc, off, size, ud):
    if off == 0x00:
        v = rcc[0]; 
        if v & 1: v |= 2
        if v & (1 << 24): v |= (1 << 25)
        return v
    if off == 0x04:
        v = rcc[4]; return (v & ~0xC) | ((v & 3) << 2)
    return rcc.get(off, 0)
def rcc_w(uc, off, size, val, ud):
    if off == 0x04 and (val & 3) == 2 and log["latency_before_pll_switch"] is None:
        log["latency_before_pll_switch"] = flash_actlr[0]
    rcc[off] = val
uc.mmio_map(0x40021000, 0x1000, rcc_r, None, rcc_w, None)

def flash_r(uc, off, size, ud): return flash_actlr[0] or 0
def flash_w(uc, off, size, val, ud):
    if off == 0: flash_actlr[0] = val
uc.mmio_map(0x40022000, 0x1000, flash_r, None, flash_w, None)

uc.mmio_map(0x40011000, 0x1000, lambda *a: 0, None, lambda *a: None, None)   # GPIOD

def usart_r(uc, off, size, ud):
    off -= 0x800
    if off == 0x00: return (1 << 7) | ((1 << 5) if rx else 0)
    if off == 0x04: return rx.pop(0) if rx else 0
    return 0
def usart_w(uc, off, size, val, ud):
    off -= 0x800
    if off == 0x04:
        tx.append(val & 0xFF)
uc.mmio_map(0x40013000, 0x1000, usart_r, None, usart_w, None)

uid = {0x7E8: 0x11223344, 0x7EC: 0xAABBCCDD}
uc.mmio_map(0x1FFFF000, 0x1000, lambda uc, off, s, ud: uid.get(off, 0), None, lambda *a: None, None)

def stk_r(uc, off, size, ud):
    if off == 0x08:
        log["cnt"] = (log["cnt"] + 480) & 0xFFFFFFFF   # +10 µs mỗi lần đọc
        return log["cnt"]
    return 0
uc.mmio_map(0xE000F000, 0x1000, stk_r, None, lambda *a: None, None)

pc = FLASH
def exchange(wire, maxins=60_000_000):
    global pc
    tx.clear(); rx.extend(wire)
    done = 0
    while done < maxins and not (tx and tx[-1] == 0x0A):
        uc.emu_start(pc, 0xFFFFFFFF, count=100_000)
        pc = uc.reg_read(UC_RISCV_REG_PC); done += 100_000
    return bytes(tx).decode(errors="replace")

def parse(r):
    a = r.strip().split(',')
    return int(a[0], 2), int(a[1], 2), a[2]

# khởi động: chạy tới khi firmware đứng chờ UART (sau vòng nop + uart_flush)
uc.emu_start(pc, 0xFFFFFFFF, count=2_000_000); pc = uc.reg_read(UC_RISCV_REG_PC)
fails = 0
def check(c, msg):
    global fails
    print(("ok:   " if c else "FAIL: ") + msg); fails += (not c)

# 1) bài hash test chính thức của AVR_Miner.py
r = exchange(b"ba29a15896fd2d792d5c4b60668bf2b9feebc51d,d0beba883d7e8cd119ea2b0e09b78f60f29e0968,10,")
print("reply:", r.strip())
n, us, did = parse(r)
check(n == 50, f"hash test nonce == 50 (got {n})")
check(us > 0, f"elapsed > 0 (got {us} us)  -> không còn ZeroDivision ở host")
check(did == "DUCOID" + "".join(f"{b:02X}" for b in (0x44,0x33,0x22,0x11,0xDD,0xCC,0xBB,0xAA))[::1] or did.startswith("DUCOID"), f"DUCOID format ({did})")
check(len(did) == 22, "DUCOID dài 22 ký tự")
check(log["latency_before_pll_switch"] == 1, f"flash latency=1 trước khi chuyển sang PLL (got {log['latency_before_pll_switch']})")

# 2) job ngẫu nhiên đối chiếu hashlib
random.seed(3)
for k in range(5):
    last = ''.join(random.choice('0123456789abcdef') for _ in range(40))
    want = random.randrange(0, 600)
    exp = hashlib.sha1((last + str(want)).encode()).hexdigest()
    n, us, _ = parse(exchange(f"{last},{exp},6,".encode()))
    check(n == want, f"job {k}: nonce {want} (got {n})")

# 3) không tìm thấy -> 0
n, us, _ = parse(exchange(b"ba29a15896fd2d792d5c4b60668bf2b9feebc51d,0000000000000000000000000000000000000000,2,"))
check(n == 0, "không tìm thấy -> nonce 0")

J = b"ba29a15896fd2d792d5c4b60668bf2b9feebc51d,d0beba883d7e8cd119ea2b0e09b78f60f29e0968,10,"
def idle(n):
    global pc
    tx.clear()
    done = 0
    while done < n:
        uc.emu_start(pc, 0xFFFFFFFF, count=100_000); pc = uc.reg_read(UC_RISCV_REG_PC); done += 100_000

# 4) byte rác không phải hex ở đầu (adapter USB-UART nhả rác khi mở cổng)
r = exchange(b"\x00\xffX" + J)
check(r.strip() != "" and parse(r)[0] == 50, f"đồng bộ lại sau byte rác đầu ({r.strip()!r})")

# 5) job nhận dở rồi im lặng > 0.5 s, sau đó job đầy đủ
rx.extend(J[:30]); idle(3_000_000)
r = exchange(J)
check(r.strip() != "" and parse(r)[0] == 50, f"bỏ phần nhận dở sau idle timeout ({r.strip()!r})")

# 6) rác trộn lẫn giữa job (hỏng) rồi job tốt kế tiếp
rx.extend(J[:50] + b"\x00" + J[50:]); idle(400_000)
r = exchange(J)
check(r.strip() != "" and parse(r)[0] == 50, f"job hỏng giữa chừng không làm treo ({r.strip()!r})")

# 7) kết thúc bằng \n thay vì ','
r = exchange(J[:-1] + b"\n")
check(r.strip() != "" and parse(r)[0] == 50, "job kết thúc bằng newline")

print("ALL PASS" if not fails else f"{fails} FAIL"); sys.exit(1 if fails else 0)
