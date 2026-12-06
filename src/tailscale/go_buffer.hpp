#ifndef KTAILCTL_GO_BUFFER_HPP
#define KTAILCTL_GO_BUFFER_HPP

#include <QByteArray>
#include <cstring>

// Copies a NUL-terminated string returned by the Go wrapper into a QByteArray.
//
// Every string handed out by the wrapper is created with C.CString(), which
// allocates len+1 bytes and always writes the terminating NUL. The JSON payloads
// never contain a raw NUL either, since json.Marshal escapes control characters.
// Failures are reported by returning nullptr, which is handled here by returning
// an empty array. This is the single place where strlen() is used on wrapper
// data, so the suppression below is intentionally limited to this one line.
//
// The caller keeps ownership of `str` and remains responsible for freeing it.
inline auto goCStringToByteArray(const char *str) -> QByteArray
{
    if (str == nullptr) {
        return {};
    }
    return {str, static_cast<qsizetype>(strlen(str))}; // NOSONAR: NUL termination is guaranteed by C.CString()
}

#endif // KTAILCTL_GO_BUFFER_HPP
