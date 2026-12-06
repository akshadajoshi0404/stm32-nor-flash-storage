/**
 * @file    status.h
 * @brief   One error-code type shared by every layer.
 *
 * Every function that can fail returns status_t; callers MUST check it.
 * Negative values = errors, 0 = success (same convention as Linux/Zephyr).
 */
#ifndef STATUS_H
#define STATUS_H

typedef enum {
    STATUS_OK               =   0,
    STATUS_ERR_PARAM        =  -1,  /* invalid argument or out-of-range address  */
    STATUS_ERR_ALIGN        =  -2,  /* address not aligned to erase unit          */
    STATUS_ERR_TIMEOUT      =  -3,  /* device busy longer than datasheet maximum  */
    STATUS_ERR_BUS          =  -4,  /* SPI/DMA transfer failed (or power lost)    */
    STATUS_ERR_NO_DEVICE    =  -5,  /* JEDEC ID read as all 0x00 / all 0xFF       */
    STATUS_ERR_UNSUPPORTED  =  -6,  /* device answered but is not supported       */
    STATUS_ERR_WRITE_ENABLE =  -7,  /* WEL bit did not latch after 06h            */
    STATUS_ERR_STATE        =  -8,  /* not initialised / powered down             */
    STATUS_ERR_NO_SPACE     =  -9,  /* storage full                               */
    STATUS_ERR_NOT_FOUND    = -10,  /* key does not exist                         */
    STATUS_ERR_CORRUPT      = -11,  /* CRC mismatch / malformed record            */
    STATUS_ERR_VERIFY       = -12,  /* read-back after program/erase mismatched   */
    STATUS_ERR_BUF_SMALL    = -13   /* caller buffer too small                    */
} status_t;

const char *status_str(status_t s);

#endif /* STATUS_H */
