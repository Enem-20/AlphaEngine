#pragma once

#undef LUAI_MAXCCALLS
#define LUAI_MAXCCALLS 40
#undef lua_number2str
#define lua_number2str alphaLuaNumberString
void alphaLuaNumberString(char* output, double value);
