/*
 * Duino-Coin Miner for CH32V003 — Final release
 * - Binary nonce + fast decimal conversion (no division)
 * - SHA1 with 16-word circular buffer
 * - HEX lookup table
 * - Free-running SysTick counter for timing (no interrupts)
 * - Job timeout 8s
 * - Full UART drain
 */

#include <stdint.h>

// Hardware registers
#define RCC_BASE        0x40021000u
#define RCC_CTLR        (*(volatile uint32_t *)(RCC_BASE + 0x00))
#define RCC_CFGR0       (*(volatile uint32_t *)(RCC_BASE + 0x04))
#define RCC_APB2PCENR   (*(volatile uint32_t *)(RCC_BASE + 0x18))

#define GPIOD_BASE      0x40011400u
#define GPIOD_CFGLR     (*(volatile uint32_t *)(GPIOD_BASE + 0x00))

#define USART1_BASE     0x40013800u
#define USART1_STATR    (*(volatile uint32_t *)(USART1_BASE + 0x00))
#define USART1_DATAR    (*(volatile uint32_t *)(USART1_BASE + 0x04))
#define USART1_BRR      (*(volatile uint32_t *)(USART1_BASE + 0x08))
#define USART1_CTLR1    (*(volatile uint32_t *)(USART1_BASE + 0x0C))

#define ESIG_BASE       0x1FFFF7E0u
#define ESIG_UNIID2     (*(volatile uint32_t *)(ESIG_BASE + 0x0C))
#define ESIG_UNIID1     (*(volatile uint32_t *)(ESIG_BASE + 0x08))

// CH32V003 SysTick: 32-bit free-running UP counter (not Cortex-M layout)
#define STK_BASE        0xE000F000u
#define STK_CTLR        (*(volatile uint32_t *)(STK_BASE + 0x00))
#define STK_CNT         (*(volatile uint32_t *)(STK_BASE + 0x08))

#define FLASH_ACTLR     (*(volatile uint32_t *)0x40022000u)

// ROTL32 / SHA1_HASH_LEN / hex_lut / hashing live in duco_core.h


// Globals
static char ducoid[23];


// memcpy implementation (tránh undefined reference)
void *memcpy(void *dest, const void *src, unsigned int n) {
    char *d = (char *)dest;
    const char *s = (const char *)src;
    while (n--) *d++ = *s++;
    return dest;
}

// System init: HSI 24 MHz -> PLL x2 = 48 MHz (flash needs 1 wait state)
static void SystemClock_Init(void) {
    RCC_CTLR |= (1u << 0); while (!(RCC_CTLR & (1u << 1)));   // HSI on
    FLASH_ACTLR = 0x01u;                                       // LATENCY = 1
    RCC_CFGR0 &= ~(1u << 16);                                  // PLLSRC = HSI
    RCC_CTLR |= (1u << 24); while (!(RCC_CTLR & (1u << 25))); // PLL on
    RCC_CFGR0 &= ~(0x0Fu << 4);                                // HPRE = /1
    RCC_CFGR0 &= ~(3u << 0);
    RCC_CFGR0 |=  (2u << 0);                                   // SW = PLL
    while ((RCC_CFGR0 & (3u << 2)) != (2u << 2));
}

static void USART1_Init(uint32_t baud) {
    RCC_APB2PCENR |= (1u << 5) | (1u << 14);
    GPIOD_CFGLR &= ~(0x0Fu << 20); GPIOD_CFGLR |= (0x0Bu << 20);
    GPIOD_CFGLR &= ~(0x0Fu << 24); GPIOD_CFGLR |= (0x04u << 24);
    uint32_t pclk = 48000000u;
    uint32_t mantissa = pclk / (16u * baud);
    uint32_t frac = ((pclk % (16u * baud)) * 16u + 8u * baud) / (16u * baud);
    if (frac > 15u) frac = 15u;
    USART1_BRR = (mantissa << 4) | frac;
    USART1_CTLR1 |= (1u << 13) | (1u << 3) | (1u << 2);
}

static void SysTick_Init(void) {
    STK_CTLR = (1u << 2) | (1u << 0);   // STCLK = HCLK (48 MHz), STE = enable, no IRQ
}

#define TICKS_PER_US   48u
#define IDLE_TICKS        (500u * 1000u * TICKS_PER_US)   // 0.5 s
#define JOB_TIMEOUT_TICKS (8000u * 1000u * TICKS_PER_US)   // 8 s, < 2^32

#define DUCO_TIMEOUT_START()   uint32_t duco_t0 = STK_CNT
#define DUCO_TIMEOUT_EXPIRED() ((uint32_t)(STK_CNT - duco_t0) > JOB_TIMEOUT_TICKS)
#include "duco_core.h"

// UART
static void uart_send(char c) {
    while (!(USART1_STATR & (1u << 7)));
    USART1_DATAR = (uint32_t)c;
}

static void uart_send_binary(uint32_t val) {
    char b[33];
    uint8_t n = duco_binary_str(val, b);
    for (uint8_t i = 0; i < n; i++) uart_send(b[i]);
}

static void uart_flush(void) {
    while (USART1_STATR & (1u << 5)) (void)USART1_DATAR;
}

static int is_hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// DUCOID
static void generate_ducoid(void) {
    uint32_t uid_low  = ESIG_UNIID2;
    uint32_t uid_high = ESIG_UNIID1;
    uint8_t uid[8];
    uid[0]=uid_low&0xFF; uid[1]=(uid_low>>8)&0xFF;
    uid[2]=(uid_low>>16)&0xFF; uid[3]=uid_low>>24;
    uid[4]=uid_high&0xFF; uid[5]=(uid_high>>8)&0xFF;
    uid[6]=(uid_high>>16)&0xFF; uid[7]=uid_high>>24;
    ducoid[0]='D'; ducoid[1]='U'; ducoid[2]='C'; ducoid[3]='O'; ducoid[4]='I'; ducoid[5]='D';
    char *p = ducoid+6;
    for (int i=0; i<8; i++) {
        *p++ = "0123456789ABCDEF"[uid[i]>>4];
        *p++ = "0123456789ABCDEF"[uid[i]&0x0F];
    }
    *p = '\0';
}


int main(void) {
    SystemClock_Init();
    USART1_Init(115200);
    SysTick_Init();
    generate_ducoid();
    for (volatile uint32_t i=0; i<100000; i++) __asm__ volatile ("nop");
    uart_flush();

    char lastHash[41], newHash[41];
    uint32_t target[5], difficulty, foundNonce, elapsed_us;

    /* Nhận job "<40 hex>,<40 hex>,<diff>," bằng máy trạng thái có đồng bộ lại:
     *  - byte rác (adapter USB-UART hay nhả rác khi mở cổng) hoặc sai định dạng -> bỏ, tìm lại đầu job
     *  - nhận dở mà im lặng quá 0.5 s -> bỏ phần dở
     * Bản cũ đọc mù đúng 40+1+40+1 byte nên lệch khung 1 byte là không bao giờ trả lời nữa. */
    while (1) {
        uint8_t stage = 0, idx = 0, ndig = 0;
        uint32_t t_last = STK_CNT;
        difficulty = 0;

        for (;;) {
            if (!(USART1_STATR & (1u << 5))) {
                if ((stage || idx) && (uint32_t)(STK_CNT - t_last) > IDLE_TICKS) { stage = 0; idx = 0; ndig = 0; difficulty = 0; }
                continue;
            }
            char c = (char)(USART1_DATAR & 0xFF);
            t_last = STK_CNT;

            int retry = 1;
            for (;;) {
                int ok = 0;
                if (stage == 0 || stage == 1) {
                    char *dst = stage == 0 ? lastHash : newHash;
                    if (is_hex(c) && idx < 40) { dst[idx++] = c; ok = 1; }
                    else if (c == ',' && idx == 40) { dst[40] = '\0'; stage++; idx = 0; ndig = 0; difficulty = 0; ok = 1; }
                } else {
                    if (c >= '0' && c <= '9' && ndig < 8) { difficulty = difficulty * 10 + (uint32_t)(c - '0'); ndig++; ok = 1; }
                    else if ((c == ',' || c == '\n' || c == '\r') && ndig > 0) { stage = 3; ok = 1; }
                }
                if (ok) break;
                stage = 0; idx = 0; ndig = 0; difficulty = 0;       /* bỏ, đồng bộ lại */
                if (!retry) break;
                retry = 0;                                           /* thử xem c có phải đầu job mới không */
            }
            if (stage == 3) break;
        }
        if (difficulty == 0) continue;
        uart_flush();  // drain all remaining

        hex_to_words(newHash, target);
        uint32_t maxNonce = difficulty * 100u + 1u;

        uint32_t t1 = STK_CNT;
        int found = ducos1a_mine(lastHash, target, maxNonce, &foundNonce);
        uint32_t t2 = STK_CNT;
        elapsed_us = (uint32_t)(t2 - t1) / TICKS_PER_US;
        if (elapsed_us == 0) elapsed_us = 1;   // host divides by this

        uart_send_binary(found ? foundNonce : 0u);   // official firmware returns 0 when not found
        uart_send(',');
        uart_send_binary(elapsed_us);
        uart_send(',');
        for (int i=0; ducoid[i]; i++) uart_send(ducoid[i]);
        uart_send('\n');
    }
    return 0;
}
