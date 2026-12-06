#include "status.h"

const char *status_str(status_t s)
{
    switch (s) {
    case STATUS_OK:               return "OK";
    case STATUS_ERR_PARAM:        return "invalid parameter";
    case STATUS_ERR_ALIGN:        return "misaligned address";
    case STATUS_ERR_TIMEOUT:      return "timeout";
    case STATUS_ERR_BUS:          return "bus error";
    case STATUS_ERR_NO_DEVICE:    return "no device";
    case STATUS_ERR_UNSUPPORTED:  return "unsupported device";
    case STATUS_ERR_WRITE_ENABLE: return "write enable failed";
    case STATUS_ERR_STATE:        return "invalid state";
    case STATUS_ERR_NO_SPACE:     return "no space";
    case STATUS_ERR_NOT_FOUND:    return "not found";
    case STATUS_ERR_CORRUPT:      return "data corrupt";
    case STATUS_ERR_VERIFY:       return "verify failed";
    case STATUS_ERR_BUF_SMALL:    return "buffer too small";
    }
    return "unknown";
}
