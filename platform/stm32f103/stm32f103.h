/**
 * @file    stm32f103.h
 * @brief   Minimal hand-written register map for STM32F103 (medium density).
 *
 * Written directly from the reference manual RM0008 and the Cortex-M3
 * Technical Reference Manual. Only the peripherals this project uses are here.
 *
 * WHY HAND-WRITTEN?  (see docs/04_DESIGN_DECISIONS.md, decision D2)
 *   - It forces you to read the reference manual: every address and bit below
 *     maps to a table in RM0008 that you can quote in an interview.
 *   - Struct/macro names mirror ST's CMSIS header (RCC->APB2ENR, SPI_CR1_SPE...)
 *     so moving to the official stm32f1xx.h later is a one-line include change.
 *   - In a production team you would use the vendor CMSIS header: it is
 *     reviewed, complete and matches the SVD file used by debuggers.
 *
 * `volatile` on every register field tells the compiler that each access has
 * a side effect and must really happen, in program order, exactly as written.
 */
#ifndef STM32F103_H
#define STM32F103_H

#include <stdint.h>

#define __IO volatile         /* read/write register */
#define __I  volatile const   /* read-only register  */

/* =========================================================================
 *  Cortex-M3 core peripherals (ARMv7-M architecture, same on every vendor)
 * ========================================================================= */
typedef struct {
    __IO uint32_t CTRL;   /* 0x00 enable, tick interrupt, clock source, COUNTFLAG */
    __IO uint32_t LOAD;   /* 0x04 reload value (24 bit) */
    __IO uint32_t VAL;    /* 0x08 current value         */
    __I  uint32_t CALIB;  /* 0x0C calibration           */
} SysTick_Type;

typedef struct {
    __IO uint32_t ISER[8];   uint32_t RESERVED0[24];   /* 0x000 set-enable    */
    __IO uint32_t ICER[8];   uint32_t RESERVED1[24];   /* 0x080 clear-enable  */
    __IO uint32_t ISPR[8];   uint32_t RESERVED2[24];   /* 0x100 set-pending   */
    __IO uint32_t ICPR[8];   uint32_t RESERVED3[24];   /* 0x180 clear-pending */
    __IO uint32_t IABR[8];   uint32_t RESERVED4[56];   /* 0x200 active        */
    __IO uint8_t  IP[240];                             /* 0x300 priority (byte per IRQ) */
} NVIC_Type;

typedef struct {
    __I  uint32_t CPUID;   /* 0x00 */
    __IO uint32_t ICSR;    /* 0x04 interrupt control/state       */
    __IO uint32_t VTOR;    /* 0x08 vector table offset           */
    __IO uint32_t AIRCR;   /* 0x0C reset control, priority group */
    __IO uint32_t SCR;     /* 0x10 sleep control                 */
    __IO uint32_t CCR;     /* 0x14 config: DIV_0_TRP, UNALIGN_TRP */
    __IO uint8_t  SHP[12]; /* 0x18 system handler priorities (exception 4..15) */
    __IO uint32_t SHCSR;   /* 0x24 system handler control/state  */
    __IO uint32_t CFSR;    /* 0x28 configurable fault status (MMFSR|BFSR|UFSR) */
    __IO uint32_t HFSR;    /* 0x2C hard fault status             */
    __IO uint32_t DFSR;    /* 0x30 debug fault status            */
    __IO uint32_t MMFAR;   /* 0x34 MemManage fault address       */
    __IO uint32_t BFAR;    /* 0x38 bus fault address             */
    __IO uint32_t AFSR;    /* 0x3C auxiliary fault status        */
} SCB_Type;

typedef struct {
    __IO uint32_t CTRL;    /* 0x00 bit0 CYCCNTENA */
    __IO uint32_t CYCCNT;  /* 0x04 free-running CPU cycle counter */
} DWT_Type;

typedef struct {
    __IO uint32_t DHCSR;   /* 0x00 bit0 C_DEBUGEN: a debugger is attached */
    __IO uint32_t DCRSR;
    __IO uint32_t DCRDR;
    __IO uint32_t DEMCR;   /* 0x0C bit24 TRCENA: enables DWT/ITM */
} CoreDebug_Type;

#define SysTick    ((SysTick_Type   *) 0xE000E010UL)
#define NVIC       ((NVIC_Type      *) 0xE000E100UL)
#define SCB        ((SCB_Type       *) 0xE000ED00UL)
#define DWT        ((DWT_Type       *) 0xE0001000UL)
#define CoreDebug  ((CoreDebug_Type *) 0xE000EDF0UL)

#define SysTick_CTRL_ENABLE      (1UL << 0)
#define SysTick_CTRL_TICKINT     (1UL << 1)
#define SysTick_CTRL_CLKSOURCE   (1UL << 2)   /* 1 = processor clock (HCLK) */

#define SCB_CCR_UNALIGN_TRP      (1UL << 3)
#define SCB_CCR_DIV_0_TRP        (1UL << 4)
#define SCB_SHCSR_MEMFAULTENA    (1UL << 16)
#define SCB_SHCSR_BUSFAULTENA    (1UL << 17)
#define SCB_SHCSR_USGFAULTENA    (1UL << 18)
#define SCB_HFSR_VECTTBL         (1UL << 1)
#define SCB_HFSR_FORCED          (1UL << 30)
#define SCB_AIRCR_VECTKEY        (0x5FAUL << 16)
#define SCB_AIRCR_PRIGROUP_Msk   (7UL << 8)
#define SCB_AIRCR_SYSRESETREQ    (1UL << 2)

#define DWT_CTRL_CYCCNTENA       (1UL << 0)
#define CoreDebug_DHCSR_C_DEBUGEN (1UL << 0)
#define CoreDebug_DEMCR_TRCENA   (1UL << 24)

/* =========================================================================
 *  STM32F103 peripherals
 * ========================================================================= */
typedef struct {
    __IO uint32_t CR;        /* 0x00 clock control: HSEON, PLLON, ready flags */
    __IO uint32_t CFGR;      /* 0x04 clock config: SW, prescalers, PLL mul    */
    __IO uint32_t CIR;       /* 0x08 */
    __IO uint32_t APB2RSTR;  /* 0x0C */
    __IO uint32_t APB1RSTR;  /* 0x10 */
    __IO uint32_t AHBENR;    /* 0x14 AHB clock enables (DMA1) */
    __IO uint32_t APB2ENR;   /* 0x18 APB2 clock enables (GPIO, SPI1, USART1) */
    __IO uint32_t APB1ENR;   /* 0x1C */
    __IO uint32_t BDCR;      /* 0x20 */
    __IO uint32_t CSR;       /* 0x24 reset-cause flags */
} RCC_TypeDef;

typedef struct {
    __IO uint32_t ACR;       /* 0x00 latency (wait states) + prefetch */
    __IO uint32_t KEYR, OPTKEYR, SR, CR, AR;
    uint32_t      RESERVED;
    __IO uint32_t OBR, WRPR;
} FLASH_TypeDef;

typedef struct {
    __IO uint32_t CRL;   /* 0x00 config pins 0..7  (4 bits each: CNF[1:0] MODE[1:0]) */
    __IO uint32_t CRH;   /* 0x04 config pins 8..15 */
    __IO uint32_t IDR;   /* 0x08 input data  */
    __IO uint32_t ODR;   /* 0x0C output data */
    __IO uint32_t BSRR;  /* 0x10 atomic bit set (low 16) / reset (high 16) */
    __IO uint32_t BRR;   /* 0x14 atomic bit reset */
    __IO uint32_t LCKR;  /* 0x18 */
} GPIO_TypeDef;

typedef struct {
    __IO uint32_t CR1;     /* 0x00 */
    __IO uint32_t CR2;     /* 0x04 */
    __IO uint32_t SR;      /* 0x08 */
    __IO uint32_t DR;      /* 0x0C */
    __IO uint32_t CRCPR, RXCRCR, TXCRCR, I2SCFGR, I2SPR;
} SPI_TypeDef;

typedef struct {
    __IO uint32_t SR;    /* 0x00 */
    __IO uint32_t DR;    /* 0x04 */
    __IO uint32_t BRR;   /* 0x08 */
    __IO uint32_t CR1;   /* 0x0C */
    __IO uint32_t CR2;   /* 0x10 */
    __IO uint32_t CR3;   /* 0x14 */
    __IO uint32_t GTPR;  /* 0x18 */
} USART_TypeDef;

typedef struct {
    __IO uint32_t ISR;   /* 0x00 interrupt status, 4 bits per channel */
    __IO uint32_t IFCR;  /* 0x04 interrupt flag clear                 */
} DMA_TypeDef;

typedef struct {
    __IO uint32_t CCR;    /* +0x00 channel config  */
    __IO uint32_t CNDTR;  /* +0x04 items to transfer (16 bit) */
    __IO uint32_t CPAR;   /* +0x08 peripheral address */
    __IO uint32_t CMAR;   /* +0x0C memory address     */
} DMA_Channel_TypeDef;

#define PERIPH_BASE       0x40000000UL
#define APB1PERIPH_BASE   (PERIPH_BASE)
#define APB2PERIPH_BASE   (PERIPH_BASE + 0x00010000UL)
#define AHBPERIPH_BASE    (PERIPH_BASE + 0x00020000UL)

#define GPIOA          ((GPIO_TypeDef *)        (APB2PERIPH_BASE + 0x0800UL))
#define GPIOB          ((GPIO_TypeDef *)        (APB2PERIPH_BASE + 0x0C00UL))
#define GPIOC          ((GPIO_TypeDef *)        (APB2PERIPH_BASE + 0x1000UL))
#define SPI1           ((SPI_TypeDef *)         (APB2PERIPH_BASE + 0x3000UL))
#define USART1         ((USART_TypeDef *)       (APB2PERIPH_BASE + 0x3800UL))
#define DMA1           ((DMA_TypeDef *)         (AHBPERIPH_BASE  + 0x0000UL))
#define DMA1_Channel1  ((DMA_Channel_TypeDef *) (AHBPERIPH_BASE  + 0x0008UL))
#define DMA1_Channel2  ((DMA_Channel_TypeDef *) (AHBPERIPH_BASE  + 0x001CUL))
#define DMA1_Channel3  ((DMA_Channel_TypeDef *) (AHBPERIPH_BASE  + 0x0030UL))
#define RCC            ((RCC_TypeDef *)         (AHBPERIPH_BASE  + 0x1000UL))
#define FLASH          ((FLASH_TypeDef *)       (AHBPERIPH_BASE  + 0x2000UL))

/* ---- RCC ---------------------------------------------------------------- */
#define RCC_CR_HSION          (1UL << 0)
#define RCC_CR_HSIRDY         (1UL << 1)
#define RCC_CR_HSEON          (1UL << 16)
#define RCC_CR_HSERDY         (1UL << 17)
#define RCC_CR_PLLON          (1UL << 24)
#define RCC_CR_PLLRDY         (1UL << 25)

#define RCC_CFGR_SW_Msk       (3UL << 0)
#define RCC_CFGR_SW_HSI       (0UL << 0)
#define RCC_CFGR_SW_PLL       (2UL << 0)
#define RCC_CFGR_SWS_Msk      (3UL << 2)
#define RCC_CFGR_SWS_PLL      (2UL << 2)
#define RCC_CFGR_HPRE_DIV1    (0UL << 4)
#define RCC_CFGR_PPRE1_DIV2   (4UL << 8)    /* APB1 must stay <= 36 MHz */
#define RCC_CFGR_PPRE2_DIV1   (0UL << 11)   /* APB2 may run at 72 MHz   */
#define RCC_CFGR_PLLSRC_HSE   (1UL << 16)   /* 0 = HSI/2               */
#define RCC_CFGR_PLLMUL_Pos   18U           /* field value = multiplier - 2 */
#define RCC_CFGR_PLLMUL_Msk   (0xFUL << RCC_CFGR_PLLMUL_Pos)

#define RCC_AHBENR_DMA1EN     (1UL << 0)
#define RCC_APB2ENR_AFIOEN    (1UL << 0)
#define RCC_APB2ENR_IOPAEN    (1UL << 2)
#define RCC_APB2ENR_IOPBEN    (1UL << 3)
#define RCC_APB2ENR_IOPCEN    (1UL << 4)
#define RCC_APB2ENR_SPI1EN    (1UL << 12)
#define RCC_APB2ENR_USART1EN  (1UL << 14)

#define RCC_CSR_RMVF          (1UL << 24)   /* write 1: clear reset flags */
#define RCC_CSR_PINRSTF       (1UL << 26)
#define RCC_CSR_PORRSTF       (1UL << 27)
#define RCC_CSR_SFTRSTF       (1UL << 28)
#define RCC_CSR_IWDGRSTF      (1UL << 29)
#define RCC_CSR_WWDGRSTF      (1UL << 30)
#define RCC_CSR_LPWRRSTF      (1UL << 31)

/* ---- Embedded flash interface -------------------------------------------- */
#define FLASH_ACR_LATENCY_2WS (2UL << 0)    /* 48 MHz < SYSCLK <= 72 MHz */
#define FLASH_ACR_PRFTBE      (1UL << 4)    /* prefetch buffer enable   */

/* ---- SPI ------------------------------------------------------------------ */
#define SPI_CR1_CPHA          (1UL << 0)
#define SPI_CR1_CPOL          (1UL << 1)
#define SPI_CR1_MSTR          (1UL << 2)
#define SPI_CR1_BR_Pos        3U            /* fPCLK / 2^(BR+1) */
#define SPI_CR1_BR_Msk        (7UL << SPI_CR1_BR_Pos)
#define SPI_CR1_SPE           (1UL << 6)
#define SPI_CR1_LSBFIRST      (1UL << 7)
#define SPI_CR1_SSI           (1UL << 8)
#define SPI_CR1_SSM           (1UL << 9)
#define SPI_CR1_DFF           (1UL << 11)

#define SPI_CR2_RXDMAEN       (1UL << 0)
#define SPI_CR2_TXDMAEN       (1UL << 1)

#define SPI_SR_RXNE           (1UL << 0)
#define SPI_SR_TXE            (1UL << 1)
#define SPI_SR_MODF           (1UL << 5)
#define SPI_SR_OVR            (1UL << 6)
#define SPI_SR_BSY            (1UL << 7)

/* ---- USART ---------------------------------------------------------------- */
#define USART_SR_ORE          (1UL << 3)
#define USART_SR_RXNE         (1UL << 5)
#define USART_SR_TC           (1UL << 6)
#define USART_SR_TXE          (1UL << 7)
#define USART_CR1_RE          (1UL << 2)
#define USART_CR1_TE          (1UL << 3)
#define USART_CR1_RXNEIE      (1UL << 5)
#define USART_CR1_UE          (1UL << 13)

/* ---- DMA ------------------------------------------------------------------ */
#define DMA_CCR_EN            (1UL << 0)
#define DMA_CCR_TCIE          (1UL << 1)
#define DMA_CCR_TEIE          (1UL << 3)
#define DMA_CCR_DIR           (1UL << 4)    /* 1 = memory -> peripheral */
#define DMA_CCR_MINC          (1UL << 7)
#define DMA_CCR_PL_MEDIUM     (1UL << 12)
#define DMA_CCR_PL_HIGH       (2UL << 12)
/* Channel n flags live at bit offset 4*(n-1): GIF, TCIF, HTIF, TEIF */
#define DMA_ISR_TCIF2         (1UL << 5)
#define DMA_ISR_TEIF2         (1UL << 7)
#define DMA_ISR_TEIF3         (1UL << 11)
#define DMA_IFCR_CGIF2        (1UL << 4)
#define DMA_IFCR_CGIF3        (1UL << 8)

/* =========================================================================
 *  Interrupt numbers (position in the vector table after the 16 core entries)
 * ========================================================================= */
typedef enum {
    DMA1_Channel2_IRQn = 12,   /* SPI1_RX */
    DMA1_Channel3_IRQn = 13,   /* SPI1_TX */
    SPI1_IRQn          = 35,
    USART1_IRQn        = 37
} IRQn_Type;

/* =========================================================================
 *  CPU intrinsics (same names as CMSIS core_cm3.h)
 * ========================================================================= */
static inline void __enable_irq(void)  { __asm volatile ("cpsie i" ::: "memory"); }
static inline void __disable_irq(void) { __asm volatile ("cpsid i" ::: "memory"); }
static inline void __DSB(void)         { __asm volatile ("dsb 0xF" ::: "memory"); }
static inline void __ISB(void)         { __asm volatile ("isb 0xF" ::: "memory"); }
static inline void __NOP(void)         { __asm volatile ("nop"); }
static inline void __WFI(void)         { __asm volatile ("wfi"); }
static inline void __BKPT(void)        { __asm volatile ("bkpt #0"); }

static inline uint32_t __get_PRIMASK(void)
{
    uint32_t r;
    __asm volatile ("mrs %0, primask" : "=r" (r));
    return r;
}

static inline void __set_PRIMASK(uint32_t v)
{
    __asm volatile ("msr primask, %0" :: "r" (v) : "memory");
}

/* STM32F1 implements 4 priority bits, in the upper nibble of each IP byte.
 * Lower number = more urgent. */
static inline void NVIC_SetPriority(IRQn_Type irq, uint32_t prio)
{
    NVIC->IP[(uint32_t)irq] = (uint8_t)((prio << 4) & 0xF0U);
}

static inline void NVIC_EnableIRQ(IRQn_Type irq)
{
    NVIC->ISER[(uint32_t)irq >> 5] = 1UL << ((uint32_t)irq & 31U);
}

static inline void NVIC_SystemReset(void)
{
    __DSB();   /* finish outstanding memory writes first */
    SCB->AIRCR = SCB_AIRCR_VECTKEY | (SCB->AIRCR & SCB_AIRCR_PRIGROUP_Msk) | SCB_AIRCR_SYSRESETREQ;
    __DSB();
    for (;;) { __NOP(); }
}

#endif /* STM32F103_H */
