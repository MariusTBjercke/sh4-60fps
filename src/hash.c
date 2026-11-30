#include "hash.h"

#include <bcrypt.h>

#define SH4_HASH_CHUNK 65536

int sh4_file_info(const wchar_t *path, unsigned long long *size_out, char sha256_hex[65])
{
    static const char hex[] = "0123456789abcdef";
    HANDLE file = INVALID_HANDLE_VALUE;
    BCRYPT_ALG_HANDLE algorithm = NULL;
    BCRYPT_HASH_HANDLE hash = NULL;
    PUCHAR object = NULL;
    DWORD object_length = 0;
    DWORD result_length = 0;
    unsigned char digest[32];
    unsigned char buffer[SH4_HASH_CHUNK];
    unsigned long long total = 0;
    int ok = 0;

    *size_out = 0;
    sha256_hex[0] = '\0';

    file = CreateFileW(path, GENERIC_READ,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return 0;
    }

    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0) {
        goto cleanup;
    }
    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR)&object_length,
                          sizeof(object_length), &result_length, 0) < 0) {
        goto cleanup;
    }
    object = (PUCHAR)HeapAlloc(GetProcessHeap(), 0, object_length);
    if (object == NULL) {
        goto cleanup;
    }
    if (BCryptCreateHash(algorithm, &hash, object, object_length, NULL, 0, 0) < 0) {
        goto cleanup;
    }

    for (;;) {
        DWORD read = 0;
        if (!ReadFile(file, buffer, sizeof(buffer), &read, NULL)) {
            goto cleanup;
        }
        if (read == 0) {
            break;
        }
        if (BCryptHashData(hash, buffer, read, 0) < 0) {
            goto cleanup;
        }
        total += read;
    }

    if (BCryptFinishHash(hash, digest, sizeof(digest), 0) < 0) {
        goto cleanup;
    }

    for (int i = 0; i < 32; ++i) {
        sha256_hex[i * 2] = hex[digest[i] >> 4];
        sha256_hex[i * 2 + 1] = hex[digest[i] & 0x0F];
    }
    sha256_hex[64] = '\0';
    *size_out = total;
    ok = 1;

cleanup:
    if (hash != NULL) {
        BCryptDestroyHash(hash);
    }
    if (object != NULL) {
        HeapFree(GetProcessHeap(), 0, object);
    }
    if (algorithm != NULL) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    CloseHandle(file);
    return ok;
}
