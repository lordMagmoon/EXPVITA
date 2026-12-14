#pragma once

// OpenSSL 1.0.2 is only safe across threads when the program gives it locks;
// without them, two HTTPS transfers at once (downloads, covers, the homebrew
// catalog) can race in its random pool and abort the app (C2-12828-1, as
// VitaOS found). OpenSSL 1.1 and later lock by themselves: then this does
// nothing. Call first thing in main, before any thread exists.

namespace net {
void initSslThreads();
}
