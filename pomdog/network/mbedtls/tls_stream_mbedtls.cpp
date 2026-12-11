// Copyright mogemimi. Distributed under the MIT license.

#include "pomdog/network/mbedtls/tls_stream_mbedtls.h"
#include "pomdog/basic/conditional_compilation.h"
#include "pomdog/basic/platform.h"
#include "pomdog/network/mbedtls/mbedtls_helper.h"
#include "pomdog/network/receive_limits.h"
#include "pomdog/network/send_limits.h"
#include "pomdog/network/socket_protocol.h"
#include "pomdog/utility/assert.h"

#if defined(POMDOG_PLATFORM_MACOSX) ||    \
    defined(POMDOG_PLATFORM_APPLE_IOS) || \
    defined(POMDOG_PLATFORM_LINUX)
#include "pomdog/network/posix/socket_helper_posix.h"
#include "pomdog/utility/error_helper.h"
#elif defined(POMDOG_PLATFORM_WIN32) || defined(POMDOG_PLATFORM_XBOX_ONE)
#include "pomdog/network/win32/socket_helper_win32.h"
#endif

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_BEGIN
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdocumentation"
#pragma clang diagnostic ignored "-Wdocumentation-unknown-command"
#pragma clang diagnostic ignored "-Wold-style-cast"
#pragma clang diagnostic ignored "-Wzero-as-null-pointer-constant"
#endif
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wredundant-decls"
#pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#endif
#include "mbedtls/error.h"
#include "mbedtls/pk.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

#if defined(POMDOG_PLATFORM_LINUX)
#include <sys/socket.h>
#include <sys/types.h>
#include <cerrno>
#endif
#if defined(POMDOG_PLATFORM_MACOSX) ||    \
    defined(POMDOG_PLATFORM_APPLE_IOS) || \
    defined(POMDOG_PLATFORM_LINUX)
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_STD_HEADERS_END

namespace pomdog::network::detail {
namespace {

using Clock = std::chrono::steady_clock;

// NOTE: The PSA key type macros expand to C-style casts, which -Wold-style-cast rejects.
POMDOG_CLANG_SUPPRESS_WARNING_PUSH
POMDOG_CLANG_SUPPRESS_WARNING("-Wold-style-cast")
POMDOG_GCC_SUPPRESS_WARNING_PUSH
POMDOG_GCC_SUPPRESS_WARNING("-Wold-style-cast")
constexpr auto psaSECPR1PublicKey = static_cast<psa_key_type_t>(PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
POMDOG_GCC_SUPPRESS_WARNING_POP
POMDOG_CLANG_SUPPRESS_WARNING_POP

/// Reports whether certificate has an ECDSA key on the NIST P-256 curve.
[[nodiscard]] bool
hasP256Key(const ::mbedtls_x509_crt& certificate)
{
    return (mbedtls_pk_get_key_type(&certificate.pk) == psaSECPR1PublicKey) &&
           (mbedtls_pk_get_bitlen(&certificate.pk) == 256);
}

/// Returns why the server certificate failed verification, as Mbed TLS
/// reports in flags.
[[nodiscard]] std::string
verifyResultToString(u32 flags)
{
    std::array<char, 512> buf;
    buf.fill(0);
    mbedtls_x509_crt_verify_info(buf.data(), buf.size(), "", flags);
    buf.back() = 0;

    // NOTE: Mbed TLS writes each reason on its own line.
    std::string text;
    std::string_view rest = buf.data();
    while (!rest.empty()) {
        const auto end = rest.find('\n');
        if (const auto line = rest.substr(0, end); !line.empty()) {
            if (!text.empty()) {
                text += ", ";
            }
            text += line;
        }
        if (end == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(end + 1);
    }
    return text;
}

#if defined(POMDOG_PLATFORM_LINUX)
/// Sends like mbedtls_net_send(), but a send to a closed connection fails
/// instead of raising SIGPIPE, which would end the process. Other platforms
/// keep mbedtls_net_send(): Winsock raises no signal, and the POSIX socket
/// helper sets SO_NOSIGPIPE on the platforms that have it.
[[nodiscard]] int
sendWithoutSignal(void* context, const unsigned char* buffer, std::size_t size)
{
    const auto descriptor = static_cast<::mbedtls_net_context*>(context)->fd;
    const auto result = ::send(descriptor, buffer, size, MSG_NOSIGNAL);
    if (result >= 0) {
        return static_cast<int>(result);
    }

    const auto errorCode = errors::toErrc(errno);
    if ((errorCode == std::errc::resource_unavailable_try_again) ||
        (errorCode == std::errc::operation_would_block) ||
        (errorCode == std::errc::interrupted)) {
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    }
    if ((errorCode == std::errc::broken_pipe) || (errorCode == std::errc::connection_reset)) {
        return MBEDTLS_ERR_NET_CONN_RESET;
    }
    return MBEDTLS_ERR_NET_SEND_FAILED;
}
#endif

/// Closes socket, a descriptor as mbedtls_net_context holds it, which the
/// connect worker got after the stream gave up on it.
void closeConnectedSocket(int socket) noexcept
{
#if defined(POMDOG_PLATFORM_MACOSX) ||    \
    defined(POMDOG_PLATFORM_APPLE_IOS) || \
    defined(POMDOG_PLATFORM_LINUX)
    ::close(socket);
#elif defined(POMDOG_PLATFORM_WIN32) || defined(POMDOG_PLATFORM_XBOX_ONE)
    ::closesocket(static_cast<::SOCKET>(socket));
#endif
}

} // namespace

TLSStreamMbedTLS::TLSStreamMbedTLS() noexcept
{
    mbedtls_net_init(&descriptor_);
    mbedtls_ssl_init(&ssl_);
    mbedtls_ssl_config_init(&sslConfig_);
}

TLSStreamMbedTLS::~TLSStreamMbedTLS()
{
    // NOTE: A socket connection in progress does not hold up the destructor;
    // its thread closes the socket that it gets.
    connectWorker_.abandon();

    closeConnection();

    mbedtls_ssl_free(&ssl_);
    mbedtls_ssl_config_free(&sslConfig_);
}

std::expected<void, std::unique_ptr<Error>>
TLSStreamMbedTLS::connect(
    std::string_view host,
    std::string_view port,
    const StreamOptions& options,
    std::shared_ptr<TrustStoreMbedTLS>&& trustStore)
{
    POMDOG_ASSERT(trustStore != nullptr);

#if defined(POMDOG_PLATFORM_WIN32) || defined(POMDOG_PLATFORM_XBOX_ONE)
    if (auto result = winsock_.startup(); !result) {
        return std::unexpected(std::move(result.error()));
    }
#endif

    // NOTE: TLS uses the PSA random generator.
    if (auto result = initializePSACrypto(); !result) {
        return std::unexpected(std::move(result.error()));
    }

    // NOTE: Set up the SSL/TLS structure
    if (auto ret = mbedtls_ssl_config_defaults(
            &sslConfig_,
            MBEDTLS_SSL_IS_CLIENT,
            MBEDTLS_SSL_TRANSPORT_STREAM,
            MBEDTLS_SSL_PRESET_DEFAULT);
        ret != 0) {
        return std::unexpected(errors::make("mbedtls_ssl_config_defaults failed, " + mbedTLSErrorToString(ret)));
    }

    // NOTE: The handshake fails unless the server certificate verifies.
    trustStore_ = std::move(trustStore);
    mbedtls_ssl_conf_authmode(&sslConfig_, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&sslConfig_, trustStore_->getCertificates(), nullptr);
    mbedtls_ssl_conf_verify(&sslConfig_, verifyCertificate, this);

    if (auto ret = mbedtls_ssl_setup(&ssl_, &sslConfig_); ret != 0) {
        return std::unexpected(errors::make("mbedtls_ssl_setup failed, " + mbedTLSErrorToString(ret)));
    }

    // NOTE: A std::string_view doesn't provide a conversion to a const char* because it doesn't store a null-terminated string.
    auto hostBuf = std::string{host};
    auto portBuf = std::string{port};

    if (auto ret = mbedtls_ssl_set_hostname(&ssl_, hostBuf.data()); ret != 0) {
        return std::unexpected(errors::make("mbedtls_ssl_set_hostname failed, " + mbedTLSErrorToString(ret)));
    }

    connectTimeout_ = options.connectTimeout;
    idleTimeout_ = options.idleTimeout;

    // NOTE: Only the blocking socket connection runs on a worker thread; it
    // does not call Mbed TLS.
    auto errorContext = "couldn't connect to TLS socket on " + hostBuf + ":" + portBuf;
#if defined(POMDOG_PLATFORM_MACOSX) ||    \
    defined(POMDOG_PLATFORM_APPLE_IOS) || \
    defined(POMDOG_PLATFORM_LINUX)
    auto connectSocket = [hostBuf = std::move(hostBuf), portBuf = std::move(portBuf), connectTimeout = options.connectTimeout]() -> std::expected<int, std::unique_ptr<Error>> {
        auto result = connectSocketPOSIX(hostBuf, portBuf, SocketProtocol::TCP, connectTimeout);
        if (!result) {
            return std::unexpected(errors::wrap(std::move(result.error()), "couldn't connect to TLS socket on " + hostBuf + ":" + portBuf));
        }
        return *result;
    };
#elif defined(POMDOG_PLATFORM_WIN32) || defined(POMDOG_PLATFORM_XBOX_ONE)
    auto connectSocket = [hostBuf = std::move(hostBuf), portBuf = std::move(portBuf), connectTimeout = options.connectTimeout, winsock = std::make_unique<WinsockLibrary>()]() -> std::expected<int, std::unique_ptr<Error>> {
        // NOTE: The thread keeps Winsock started on its own, since it may close
        // the socket after the stream is gone.
        if (auto started = winsock->startup(); !started) {
            return std::unexpected(std::move(started.error()));
        }
        auto result = connectSocketWin32(hostBuf, portBuf, SocketProtocol::TCP, connectTimeout);
        if (!result) {
            return std::unexpected(errors::wrap(std::move(result.error()), "couldn't connect to TLS socket on " + hostBuf + ":" + portBuf));
        }
        return static_cast<int>(*result);
    };
#endif
    connectWorker_.start(std::move(connectSocket), closeConnectedSocket, options.connectTimeout, std::move(errorContext));

    state_ = State::Connecting;

    return {};
}

void TLSStreamMbedTLS::update()
{
    if (connectWorker_.isRunning()) {
        auto result = connectWorker_.poll();
        if (!result.has_value()) {
            return;
        }
        takeConnectedSocket(std::move(*result));
    }

    if (state_ == State::Handshaking) {
        handshake();
    }

    if (state_ == State::Connected) {
        flushSendBuffer();
        if (state_ != State::Connected) {
            return;
        }
        // NOTE: Read before the idle check, so that bytes that arrived while
        // the game did not call update(), such as during a long load, count.
        readSocket();
        if (state_ != State::Connected) {
            return;
        }
        if ((idleTimeout_ > Duration::zero()) && ((Clock::now() - lastActiveTime_) > idleTimeout_)) {
            disconnect(errors::make("timeout socket connection"));
        }
    }
}

std::optional<StreamEvent>
TLSStreamMbedTLS::pollEvent()
{
    if (events_.empty()) {
        return std::nullopt;
    }
    auto event = std::move(events_.front());
    events_.pop_front();
    return event;
}

void TLSStreamMbedTLS::takeConnectedSocket(std::expected<int, std::unique_ptr<Error>>&& result)
{
    // NOTE: close() gives up the worker, so a closed stream gets no socket.
    POMDOG_ASSERT(state_ == State::Connecting);
    if (!result) {
        disconnect(std::move(result.error()));
        return;
    }
    descriptor_.fd = *result;

    if (auto ret = mbedtls_net_set_nonblock(&descriptor_); ret != 0) {
        disconnect(errors::make("mbedtls_net_set_nonblock failed, " + mbedTLSErrorToString(ret)));
        return;
    }
#if defined(POMDOG_PLATFORM_LINUX)
    mbedtls_ssl_set_bio(&ssl_, &descriptor_, sendWithoutSignal, mbedtls_net_recv, nullptr);
#else
    mbedtls_ssl_set_bio(&ssl_, &descriptor_, mbedtls_net_send, mbedtls_net_recv, nullptr);
#endif

    handshakeStartTime_ = Clock::now();
    state_ = State::Handshaking;
}

void TLSStreamMbedTLS::handshake()
{
    POMDOG_ASSERT(state_ == State::Handshaking);

    // NOTE: Perform the SSL/TLS handshake
    const auto ret = mbedtls_ssl_handshake(&ssl_);
    if ((ret == MBEDTLS_ERR_SSL_WANT_READ) || (ret == MBEDTLS_ERR_SSL_WANT_WRITE)) {
        if ((Clock::now() - handshakeStartTime_) > connectTimeout_) {
            disconnect(errors::make("TLS handshake timed out"));
        }
        return;
    }

    // NOTE: Mbed TLS returns MBEDTLS_ERR_X509_CERT_VERIFY_FAILED when the
    // chain fails, and MBEDTLS_ERR_SSL_BAD_CERTIFICATE when a check after the
    // chain fails, such as the key usage of the server's certificate or, with
    // TLS 1.2, the curve of its key. Both leave flags in the verify result. A
    // malformed Certificate message also returns the latter, but leaves the
    // result unavailable, which mbedtls_ssl_get_verify_result() reports as -1u.
    if ((ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) || (ret == MBEDTLS_ERR_SSL_BAD_CERTIFICATE)) {
        const auto flags = mbedtls_ssl_get_verify_result(&ssl_);
        if (!chainRejection_.empty()) {
            // NOTE: Only verifyCertificate() sets MBEDTLS_X509_BADCERT_OTHER,
            // so the other flags are what Mbed TLS found, such as an unknown
            // root or another host name. Report them too, so that fixing the
            // rejected certificate alone does not look like enough.
            auto message = chainRejection_;
            if (const auto otherFlags = flags & ~static_cast<u32>(MBEDTLS_X509_BADCERT_OTHER); otherFlags != 0) {
                message += "; the server certificate also failed verification: " + verifyResultToString(otherFlags);
            }
            disconnect(errors::make(std::move(message)));
            return;
        }
        if ((flags != 0) && (flags != std::numeric_limits<u32>::max())) {
            disconnect(errors::make("the server certificate failed verification: " + verifyResultToString(flags)));
            return;
        }
    }
    if (ret != 0) {
        disconnect(errors::make("mbedtls_ssl_handshake failed, " + mbedTLSErrorToString(ret)));
        return;
    }

    state_ = State::Connected;

    // NOTE: Update timestamp of last connection
    lastActiveTime_ = Clock::now();

    events_.push_back(StreamEvent{.kind = StreamEventKind::Connected, .data = {}, .error = nullptr});
}

std::expected<void, std::unique_ptr<Error>>
TLSStreamMbedTLS::write(std::span<const u8> data)
{
    if (state_ != State::Connected) {
        return std::unexpected(errors::make("the TLS stream is not connected"));
    }

    // NOTE: The check comes before the new bytes, so that one write may be
    // larger than the limit, such as the body of an HTTP request.
    if ((sendBuffer_.size() - sentSize_) > maxPendingSendSize) {
        disconnect(errors::make("more than " + std::to_string(maxPendingSendSize) + " bytes wait to be sent, because the peer reads too slowly"));
        return {};
    }

    sendBuffer_.insert(std::end(sendBuffer_), std::begin(data), std::end(data));
    flushSendBuffer();
    return {};
}

void TLSStreamMbedTLS::flushSendBuffer()
{
    POMDOG_ASSERT(state_ == State::Connected);

    while (sentSize_ < sendBuffer_.size()) {
        const auto rest = std::span{sendBuffer_}.subspan(sentSize_);

        // NOTE: After MBEDTLS_ERR_SSL_WANT_WRITE, Mbed TLS keeps the record
        // that it built, and a later call sends it. That call reports the size
        // that it is given as written, so it must be given the same size.
        const auto size = (pendingWriteSize_ > 0) ? pendingWriteSize_ : rest.size();
        POMDOG_ASSERT(size <= rest.size());

        const auto ret = mbedtls_ssl_write(&ssl_, rest.data(), size);
        if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            // NOTE: A TLS 1.3 server may send session tickets after the
            // handshake. Mbed TLS reports each one before it writes.
            continue;
        }
        if ((ret == MBEDTLS_ERR_SSL_WANT_READ) || (ret == MBEDTLS_ERR_SSL_WANT_WRITE)) {
            pendingWriteSize_ = size;
            break;
        }
        pendingWriteSize_ = 0;

        if (ret < 0) {
            disconnect(errors::make("mbedtls_ssl_write failed, " + mbedTLSErrorToString(ret)));
            return;
        }

        // NOTE: Mbed TLS writes one record per call, so it may write less than size.
        POMDOG_ASSERT(ret > 0);
        sentSize_ += static_cast<std::size_t>(ret);

        // NOTE: Update timestamp of last read/write
        lastActiveTime_ = Clock::now();
    }

    // NOTE: Drop the sent part once it is half of the buffer, so that each
    // byte of a large write moves at most once.
    if ((sentSize_ * 2) >= sendBuffer_.size()) {
        sendBuffer_.erase(std::begin(sendBuffer_), std::next(std::begin(sendBuffer_), static_cast<std::ptrdiff_t>(sentSize_)));
        sentSize_ = 0;
    }
}

void TLSStreamMbedTLS::close()
{
    connectWorker_.abandon();
    closeConnection();
    state_ = State::Closed;
    events_.clear();
}

bool TLSStreamMbedTLS::isConnected() const noexcept
{
    return state_ == State::Connected;
}

void TLSStreamMbedTLS::disconnect(std::unique_ptr<Error>&& err)
{
    closeConnection();
    state_ = State::Closed;
    events_.push_back(StreamEvent{.kind = StreamEventKind::Disconnected, .data = {}, .error = std::move(err)});
}

int TLSStreamMbedTLS::verifyCertificate(void* context, ::mbedtls_x509_crt* certificate, int depth, u32* flags)
{
    auto* stream = static_cast<TLSStreamMbedTLS*>(context);
    POMDOG_ASSERT(stream != nullptr);
    POMDOG_ASSERT(certificate != nullptr);
    POMDOG_ASSERT(flags != nullptr);

    const auto reject = [&](std::string_view reason) {
        *flags |= static_cast<u32>(MBEDTLS_X509_BADCERT_OTHER);
        if (stream->chainRejection_.empty()) {
            stream->chainRejection_ = "the server certificate chain has " + std::string{reason} + ": " + getSubjectName(*certificate);
        }
    };

    // NOTE: Mbed TLS calls this for each certificate of the chain that it
    // built, from the root to the server's, so a distrusted key fails the
    // handshake wherever it is, including in a cross-signed copy.
    if (stream->trustStore_->isDistrusted(*certificate)) {
        reject("a distrusted key");
    }

    // NOTE: Chrome stops trusting certificate authorities with ECDSA P-256
    // keys on 2027-03-15 in chains that lead to a root of the Chrome Root
    // Store, so a store of public roots rejects them too, while a private one
    // accepts them as Chrome does. A certificate above the server's, the root
    // included, is a certificate authority. The server's own certificate may
    // keep a P-256 key.
    if ((depth > 0) && stream->trustStore_->rejectsP256CertificateAuthorities() && hasP256Key(*certificate)) {
        reject("a certificate authority with an ECDSA P-256 key");
    }
    return 0;
}

void TLSStreamMbedTLS::closeConnection() noexcept
{
    if (state_ == State::Connected) {
        mbedtls_ssl_close_notify(&ssl_);
    }
    mbedtls_net_free(&descriptor_);
    sendBuffer_.clear();
    pendingWriteSize_ = 0;
}

void TLSStreamMbedTLS::readSocket()
{
    POMDOG_ASSERT(state_ == State::Connected);

    if (receiveBuffer_.empty()) {
        receiveBuffer_.resize(receiveBufferSize);
    }

    // NOTE: Read until the connection has no more bytes, and report them as
    // one event before the stream closes. Each call returns at most one TLS
    // record, which may already wait inside Mbed TLS.
    std::vector<u8> data;
    std::unique_ptr<Error> err;
    bool isEndOfStream = false;
    while (data.size() < maxReceiveSizePerUpdate) {
        const auto size = std::min(receiveBuffer_.size(), maxReceiveSizePerUpdate - data.size());
        const auto ret = mbedtls_ssl_read(&ssl_, reinterpret_cast<unsigned char*>(receiveBuffer_.data()), size);

        if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
            // NOTE: A TLS 1.3 server may send session tickets after the
            // handshake. Mbed TLS reports each one before application data.
            continue;
        }
        if ((ret == MBEDTLS_ERR_SSL_WANT_READ) || (ret == MBEDTLS_ERR_SSL_WANT_WRITE)) {
            break;
        }
        if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
            isEndOfStream = true;
            break;
        }
        if (ret == 0) {
            // NOTE: Zero means that the connection closed without close_notify,
            // as a man-in-the-middle can close it to cut the data short (RFC
            // 8446, section 6.1), so the stream reports an error.
            err = errors::make("the TLS connection closed without close_notify");
            break;
        }
        if (ret < 0) {
            err = errors::make("mbedtls_ssl_read failed, " + mbedTLSErrorToString(ret));
            break;
        }

        const auto readSize = static_cast<std::size_t>(ret);
        if (readSize > size) {
            err = errors::make("read size is larger than buffer size");
            break;
        }

        const auto view = std::span{receiveBuffer_}.first(readSize);
        data.insert(std::end(data), std::begin(view), std::end(view));
    }

    if (!data.empty()) {
        // NOTE: Update timestamp of last read/write
        lastActiveTime_ = Clock::now();
        events_.push_back(StreamEvent{.kind = StreamEventKind::Received, .data = std::move(data), .error = nullptr});
    }
    if ((err != nullptr) || isEndOfStream) {
        disconnect(std::move(err));
    }
}

} // namespace pomdog::network::detail
