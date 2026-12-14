#include "ssl_threads.hpp"

#include <openssl/crypto.h>
#include <openssl/opensslv.h>

#if OPENSSL_VERSION_NUMBER < 0x10100000L
#include <pthread.h>
#include <cstdint>

#include <vector>

namespace {

std::vector<pthread_mutex_t> *locks = nullptr;

void lockCallback(int mode, int n, const char *, int)
{
    if (mode & CRYPTO_LOCK) {
        pthread_mutex_lock(&(*locks)[n]);
    } else {
        pthread_mutex_unlock(&(*locks)[n]);
    }
}

unsigned long threadId() { return static_cast<unsigned long>(reinterpret_cast<uintptr_t>(pthread_self())); }

} // namespace

namespace net {
void initSslThreads()
{
    if (locks != nullptr) {
        return;
    }
    locks = new std::vector<pthread_mutex_t>(CRYPTO_num_locks());
    for (pthread_mutex_t &lock : *locks) {
        pthread_mutex_init(&lock, nullptr);
    }
    CRYPTO_set_id_callback(threadId);
    CRYPTO_set_locking_callback(lockCallback);
}
} // namespace net

#else

namespace net {
void initSslThreads() {}
} // namespace net

#endif
