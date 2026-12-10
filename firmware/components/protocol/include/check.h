#ifndef CHECK_H
#define CHECK_H

_Noreturn void check_failed(const char* file, int line);

#define CHECK(cond) ((cond) ? (void)0 : check_failed(__FILE__, __LINE__))

#endif
