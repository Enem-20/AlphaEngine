#include "ErrorCtx.hpp"

namespace Alpha {

    const std::string& ErrorCtx::getError() const {
        return _error;
    }

    uint32_t ErrorCtx::getErrorCode() const {
        return _errorCode;
    } 

}