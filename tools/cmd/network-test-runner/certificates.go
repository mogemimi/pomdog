// Copyright mogemimi. Distributed under the MIT license.

package main

import (
	"crypto"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/rsa"
	"crypto/sha256"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/hex"
	"encoding/pem"
	"fmt"
	"math/big"
	"net"
	"time"
)

// certificates holds the certificates of the TLS servers. The runner creates
// them at each start, so no key is kept on disk or in the repository.
type certificates struct {
	// caPEM holds the roots, in PEM format, that the tests trust: an ECDSA
	// P-384 root, an ECDSA P-256 root, and an RSA root.
	caPEM []byte

	// server is the certificate for 127.0.0.1 with an ECDSA key, which the
	// ECDSA P-384 root signs.
	server tls.Certificate

	// rsaServer is the certificate for 127.0.0.1 with an RSA key, which the RSA
	// root signs.
	rsaServer tls.Certificate

	// p256CAServer is the certificate for 127.0.0.1 with an ECDSA key, which an
	// intermediate authority with an ECDSA P-256 key signs, with that
	// intermediate. The ECDSA P-384 root signs the intermediate.
	p256CAServer tls.Certificate

	// p256RootServer is the certificate for 127.0.0.1 with an ECDSA key, which
	// a root with an ECDSA P-256 key signs.
	p256RootServer tls.Certificate

	// wrongUsageServer is the certificate for 127.0.0.1 with an ECDSA key,
	// which the ECDSA P-384 root signs, and whose extended key usage allows
	// only client authentication.
	wrongUsageServer tls.Certificate

	// untrusted is a self-signed certificate for 127.0.0.1, which no trust
	// store of the tests holds.
	untrusted tls.Certificate

	// caKeyHash and serverKeyHash are the SHA-256 hashes, in hexadecimal, of
	// the SubjectPublicKeyInfo of the ECDSA P-384 root and of server, which
	// the tests distrust.
	caKeyHash     string
	serverKeyHash string
}

// newCertificates creates the roots and the certificates of the TLS servers.
// The server certificates name only the IP address 127.0.0.1, so a client that
// connects to "localhost" sees a name that does not match.
func newCertificates() (*certificates, error) {
	// NOTE: A trust store with rejectP256CertificateAuthorities rejects a
	// certificate authority with an ECDSA P-256 key, as Chrome does for public
	// roots from March 15, 2027, so the root of most servers has a P-384 key
	// that the tests trust with or without it. Another root has a P-256 key,
	// so that the tests cover a rejected root besides a rejected intermediate.
	caKey, err := ecdsa.GenerateKey(elliptic.P384(), rand.Reader)
	if err != nil {
		return nil, fmt.Errorf("failed to generate the CA key: %w", err)
	}
	ca, err := newCA("Pomdog Network Test CA", caKey, nil, nil)
	if err != nil {
		return nil, err
	}
	rsaCAKey, err := rsa.GenerateKey(rand.Reader, 2048)
	if err != nil {
		return nil, fmt.Errorf("failed to generate the RSA CA key: %w", err)
	}
	rsaCA, err := newCA("Pomdog Network Test RSA CA", rsaCAKey, nil, nil)
	if err != nil {
		return nil, err
	}
	p256CAKey, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return nil, fmt.Errorf("failed to generate the P-256 CA key: %w", err)
	}
	p256CA, err := newCA("Pomdog Network Test P-256 Intermediate CA", p256CAKey, ca, caKey)
	if err != nil {
		return nil, err
	}
	p256RootKey, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		return nil, fmt.Errorf("failed to generate the P-256 root key: %w", err)
	}
	p256Root, err := newCA("Pomdog Network Test P-256 Root CA", p256RootKey, nil, nil)
	if err != nil {
		return nil, err
	}

	server, err := newServerCertificate("Pomdog Network Test Server", ca, caKey)
	if err != nil {
		return nil, err
	}
	rsaServer, err := newServerCertificate("Pomdog Network Test RSA Server", rsaCA, rsaCAKey)
	if err != nil {
		return nil, err
	}
	p256CAServer, err := newServerCertificate("Pomdog Network Test P-256 CA Server", p256CA, p256CAKey)
	if err != nil {
		return nil, err
	}
	p256CAServer.Certificate = append(p256CAServer.Certificate, p256CA.Raw)
	p256RootServer, err := newServerCertificate("Pomdog Network Test P-256 Root Server", p256Root, p256RootKey)
	if err != nil {
		return nil, err
	}
	wrongUsageServer, err := newLeafCertificate("Pomdog Network Test Wrong Usage Server", ca, caKey, x509.ExtKeyUsageClientAuth)
	if err != nil {
		return nil, err
	}
	untrusted, err := newServerCertificate("Pomdog Network Test Untrusted Server", nil, nil)
	if err != nil {
		return nil, err
	}
	serverCert, err := x509.ParseCertificate(server.Certificate[0])
	if err != nil {
		return nil, fmt.Errorf("failed to parse the server certificate: %w", err)
	}

	caPEM := pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: ca.Raw})
	caPEM = append(caPEM, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: rsaCA.Raw})...)
	caPEM = append(caPEM, pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: p256Root.Raw})...)

	return &certificates{
		caPEM:            caPEM,
		server:           server,
		rsaServer:        rsaServer,
		p256CAServer:     p256CAServer,
		p256RootServer:   p256RootServer,
		wrongUsageServer: wrongUsageServer,
		untrusted:        untrusted,
		caKeyHash:        keyHash(ca),
		serverKeyHash:    keyHash(serverCert),
	}, nil
}

// newCA returns a certificate authority for key that parent signs with
// parentKey, or a self-signed root when parent is nil.
func newCA(commonName string, key crypto.Signer, parent *x509.Certificate, parentKey crypto.Signer) (*x509.Certificate, error) {
	template, err := newTemplate(commonName)
	if err != nil {
		return nil, err
	}
	template.KeyUsage = x509.KeyUsageCertSign | x509.KeyUsageCRLSign
	template.BasicConstraintsValid = true
	template.IsCA = true

	if parent == nil {
		parent = template
		parentKey = key
	}
	der, err := x509.CreateCertificate(rand.Reader, template, parent, key.Public(), parentKey)
	if err != nil {
		return nil, fmt.Errorf("failed to create the certificate of %q: %w", commonName, err)
	}
	cert, err := x509.ParseCertificate(der)
	if err != nil {
		return nil, fmt.Errorf("failed to parse the certificate of %q: %w", commonName, err)
	}
	return cert, nil
}

// keyHash returns the SHA-256 hash of the SubjectPublicKeyInfo of cert in
// hexadecimal, as a .dkeys file lists it.
func keyHash(cert *x509.Certificate) string {
	hash := sha256.Sum256(cert.RawSubjectPublicKeyInfo)
	return hex.EncodeToString(hash[:])
}

// newTemplate returns a certificate template with a random serial number,
// valid from an hour ago for a day.
func newTemplate(commonName string) (*x509.Certificate, error) {
	serialNumber, err := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	if err != nil {
		return nil, fmt.Errorf("failed to generate a serial number: %w", err)
	}

	// NOTE: Start an hour ago, so that a clock that is a little behind still
	// accepts the certificate.
	now := time.Now()
	return &x509.Certificate{
		SerialNumber: serialNumber,
		Subject:      pkix.Name{CommonName: commonName},
		NotBefore:    now.Add(-time.Hour),
		NotAfter:     now.Add(24 * time.Hour),
	}, nil
}

// newServerCertificate returns a server certificate for 127.0.0.1 that parent
// signs with parentKey, or a self-signed one when parent is nil. Its key is of
// the same type as parentKey, and an ECDSA one when parent is nil.
func newServerCertificate(commonName string, parent *x509.Certificate, parentKey crypto.Signer) (tls.Certificate, error) {
	return newLeafCertificate(commonName, parent, parentKey, x509.ExtKeyUsageServerAuth)
}

// newLeafCertificate returns a certificate for 127.0.0.1 as
// newServerCertificate does, with usage as its only extended key usage.
func newLeafCertificate(commonName string, parent *x509.Certificate, parentKey crypto.Signer, usage x509.ExtKeyUsage) (tls.Certificate, error) {
	var key crypto.Signer
	var err error
	if _, isRSA := parentKey.(*rsa.PrivateKey); isRSA {
		key, err = rsa.GenerateKey(rand.Reader, 2048)
	} else {
		key, err = ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	}
	if err != nil {
		return tls.Certificate{}, fmt.Errorf("failed to generate the key of %q: %w", commonName, err)
	}
	template, err := newTemplate(commonName)
	if err != nil {
		return tls.Certificate{}, err
	}
	template.KeyUsage = x509.KeyUsageDigitalSignature
	template.ExtKeyUsage = []x509.ExtKeyUsage{usage}
	template.IPAddresses = []net.IP{net.IPv4(127, 0, 0, 1)}

	if parent == nil {
		parent = template
		parentKey = key
	}
	der, err := x509.CreateCertificate(rand.Reader, template, parent, key.Public(), parentKey)
	if err != nil {
		return tls.Certificate{}, fmt.Errorf("failed to create the certificate of %q: %w", commonName, err)
	}
	return tls.Certificate{Certificate: [][]byte{der}, PrivateKey: key}, nil
}
