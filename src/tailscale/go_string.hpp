#ifndef KTAILCTL_GO_STRING_HPP
#define KTAILCTL_GO_STRING_HPP

#include <QByteArray>
#include <QString>
#include <libktailctl_wrapper.h>

// Passes a QString to the Go wrapper, whose functions take strings as GoString* (pointer + length, not NUL-terminated).
//
// Go does not copy the bytes, so the holder owns the UTF-8 encoded text and has to outlive the call it is passed to:
//
//     GoStringHolder address(mAddress);
//     tailscalePing(address.get(), timeoutSeconds);
//
// See go_buffer.hpp for the opposite direction (strings returned by the wrapper).
class GoStringHolder
{
public:
    explicit GoStringHolder(const QString &string)
        : mUtf8(string.toUtf8())
        , mGo{.p = mUtf8.constData(), .n = static_cast<GoInt>(mUtf8.size())}
    {
    }
    ~GoStringHolder() = default;
    // mGo points into mUtf8, so copying or moving would leave it pointing at the wrong buffer.
    GoStringHolder(const GoStringHolder &) = delete;
    GoStringHolder(GoStringHolder &&) = delete;
    auto operator=(const GoStringHolder &) -> GoStringHolder & = delete;
    auto operator=(GoStringHolder &&) -> GoStringHolder & = delete;

    [[nodiscard]] auto get() noexcept -> GoString *
    {
        return &mGo;
    }

private:
    QByteArray mUtf8;
    GoString mGo;
};

#endif // KTAILCTL_GO_STRING_HPP
