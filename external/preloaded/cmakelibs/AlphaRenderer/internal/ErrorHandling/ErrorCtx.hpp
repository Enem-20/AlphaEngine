#ifndef C_ERROR_CTX_HPP
#define C_ERROR_CTX_HPP

#include <string>
#include <cstdint>

namespace Alpha {
    class ErrorCtx {
        std::string _error = "";
        uint32_t    _errorCode = 0;
    public:
        ErrorCtx() = default;

        const std::string& getError() const;
        uint32_t getErrorCode() const; 
    };
}

#endif