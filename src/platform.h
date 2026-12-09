#ifndef PLATFORM_H
#define PLATFORM_H

#include <cstdint>
#include <cstddef>

void now_string(char *buf, size_t size);
int64_t mono_ms();
void sleep_ms(int ms);
int64_t my_pid();
bool self_path(char *buf, size_t size);

#endif
