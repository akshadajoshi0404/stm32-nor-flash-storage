#include "gpio.h"

void gpio_config(GPIO_TypeDef *port, uint32_t pin, uint32_t mode)
{
    volatile uint32_t *reg = (pin < 8U) ? &port->CRL : &port->CRH;
    uint32_t shift = (pin & 7U) * 4U;
    *reg = (*reg & ~(0xFUL << shift)) | ((mode & 0xFUL) << shift);
}
