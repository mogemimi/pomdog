// Copyright mogemimi. Distributed under the MIT license.

#pragma once

#include "tests/testing/testing.h"

POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_BEGIN
#include <string_view>
POMDOG_SUPPRESS_WARNINGS_GENERATED_BY_TESTING_HEADERS_END

// NOTE: tools/cmd/network-test-runner starts the local servers and passes their
// addresses on the command line. Its README describes how each server answers.
// The TLS servers have certificates for the IP address 127.0.0.1, and all of
// them except the untrusted one chain up to a root in `getCAFile()`.

namespace pomdog::testing {

/// Returns the address of the local HTTP server, such as `127.0.0.1:50000`,
/// that `--http-server` named.
[[nodiscard]] std::string_view
getHTTPServerAddress() noexcept;

/// Returns the address of the local HTTPS server, which answers as the HTTP
/// server does and `--https-server` named.
[[nodiscard]] std::string_view
getHTTPSServerAddress() noexcept;

/// Returns the address of the local HTTPS server that answers as the HTTP
/// server does over TLS 1.2 only, which `--tls12-https-server` named.
[[nodiscard]] std::string_view
getTLS12HTTPSServerAddress() noexcept;

/// Returns the address of the local HTTPS server that answers as the HTTP
/// server does with an RSA certificate chain, which `--rsa-https-server`
/// named.
[[nodiscard]] std::string_view
getRSAHTTPSServerAddress() noexcept;

/// Returns the address of the local TCP server that echoes each line, which
/// `--tcp-server` named.
[[nodiscard]] std::string_view
getTCPServerAddress() noexcept;

/// Returns the address of the local TLS server that echoes each line, which
/// `--tls-server` named.
[[nodiscard]] std::string_view
getTLSServerAddress() noexcept;

/// Returns the address of the local TLS server that echoes each line with a
/// self-signed certificate, which `--untrusted-tls-server` named.
[[nodiscard]] std::string_view
getUntrustedTLSServerAddress() noexcept;

/// Returns the address of the local TLS server that echoes each line with a
/// certificate that an intermediate authority with an ECDSA P-256 key signs,
/// which `--p256-ca-tls-server` named. The ECDSA P-384 root in `getCAFile()`
/// signs the intermediate.
[[nodiscard]] std::string_view
getP256CATLSServerAddress() noexcept;

/// Returns the address of the local TLS server that echoes each line with a
/// certificate that the root with an ECDSA P-256 key in `getCAFile()` signs,
/// which `--p256-root-tls-server` named.
[[nodiscard]] std::string_view
getP256RootTLSServerAddress() noexcept;

/// Returns the address of the local TLS server that echoes each line with a
/// certificate whose extended key usage allows only client authentication,
/// which `--wrong-usage-tls-server` named. The chain verifies, but the TLS
/// client rejects the certificate in a check after the chain.
[[nodiscard]] std::string_view
getWrongUsageTLSServerAddress() noexcept;

/// Returns the address of the local UDP server that echoes each datagram,
/// which `--udp-server` named.
[[nodiscard]] std::string_view
getUDPServerAddress() noexcept;

/// Returns an address where nothing listens, so that a TCP connection to it is
/// refused, which `--closed-tcp-server` named.
[[nodiscard]] std::string_view
getClosedTCPServerAddress() noexcept;

/// Returns the path of the root certificates in PEM format, which `--ca-file`
/// named: an ECDSA P-384 root, an ECDSA P-256 root, and an RSA root.
[[nodiscard]] std::string_view
getCAFile() noexcept;

/// Returns the SHA-256 hash of the SubjectPublicKeyInfo of the ECDSA P-384 root
/// in `--ca-file`, in hexadecimal, which `--ca-key-hash` named.
[[nodiscard]] std::string_view
getCAKeyHash() noexcept;

/// Returns the SHA-256 hash of the SubjectPublicKeyInfo of the certificate of
/// the local HTTPS and TLS servers, in hexadecimal, which `--server-key-hash`
/// named.
[[nodiscard]] std::string_view
getServerKeyHash() noexcept;

} // namespace pomdog::testing
