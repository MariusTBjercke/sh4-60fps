#pragma once

#include <windows.h>

/* SHA-256 of a file and its size, via CNG (bcrypt.dll). Returns 1 on success;
 * on failure size is 0 and sha256_hex is the empty string. */
int sh4_file_info(const wchar_t *path, unsigned long long *size_out, char sha256_hex[65]);
