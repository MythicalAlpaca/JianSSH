#include "jianssh/util/crypto_bridge.h"

#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

extern "C" {

int js_crypto_random(uint8_t* out, size_t len) {
    if (!out && len > 0) return 1;
    const int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 1;
    size_t done = 0;
    while (done < len) {
        const ssize_t n = read(fd, out + done, len - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return 1;
        }
        if (n == 0) {
            close(fd);
            return 1;
        }
        done += static_cast<size_t>(n);
    }
    close(fd);
    return 0;
}

int js_crypto_kdf(uint8_t* key32, const uint8_t*, size_t, const uint8_t*, uint32_t, uint32_t, uint32_t) {
    if (key32) js_crypto_wipe(key32, 32);
    return 1;
}

int js_crypto_encrypt(uint8_t*, uint8_t*, const uint8_t*, size_t, const uint8_t*, size_t, const uint8_t*, const uint8_t*) {
    return 1;
}

int js_crypto_decrypt(uint8_t* plain, const uint8_t*, size_t len, const uint8_t*, const uint8_t*, size_t, const uint8_t*, const uint8_t*) {
    if (plain && len > 0) js_crypto_wipe(plain, len);
    return 1;
}

void js_crypto_wipe(uint8_t* data, size_t len) {
    if (!data || len == 0) return;
    volatile uint8_t* p = data;
    for (size_t i = 0; i < len; ++i) p[i] = 0;
}

} // extern "C"
