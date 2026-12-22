# Certificate test files

Made with OpenSSL 3 on 2026-12-08 for `x509_test`; the private keys were thrown away.

| File | Holds |
| --- | --- |
| `server.pem` | RSA 2048, self-signed, `CN=test.example, O=fileEm Test, C=NL`, serial `1A:2B:3C`, 2026-12-08 09:58:28 to 2036-12-05 09:58:28 UTC, alternative names `DNS:test.example`, `DNS:www.test.example`, `IP:192.0.2.1`, key usage digital signature + key encipherment, extended key usage TLS server |
| `ca-ec.der` | DER, EC P-256, `CN=Test CA`, serial 7, CA with path length 0, 2026-12-08 09:58:29 to 2027-01-07 09:58:29 UTC |
| `chain.pem` | `server.pem` followed by `ca-ec.der` in PEM |
| `chain.p7b`, `chain-der.p7b` | the certificates of `chain.pem` as PKCS#7, PEM and DER (2026-12-22) |
| `bare-base64.cer` | `server.pem` without its BEGIN and END lines, CRLF line ends (2026-12-22) |
| `utf16.cer` | `server.pem` as UTF-16 with a byte order mark and CRLF line ends (2026-12-22) |

```
openssl req -x509 -newkey rsa:2048 -nodes -keyout key.pem -out server.pem -days 3650 \
  -subj "/C=NL/O=fileEm Test/CN=test.example" \
  -addext "subjectAltName=DNS:test.example,DNS:www.test.example,IP:192.0.2.1" \
  -addext "keyUsage=critical,digitalSignature,keyEncipherment" -addext "extendedKeyUsage=serverAuth" -set_serial 0x1A2B3C
openssl ecparam -name prime256v1 -genkey -noout -out ec.key
openssl req -x509 -new -key ec.key -out ec.pem -days 30 -subj "/CN=Test CA" \
  -addext "basicConstraints=critical,CA:TRUE,pathlen:0" -set_serial 7
openssl x509 -in ec.pem -outform der -out ca-ec.der
openssl crl2pkcs7 -nocrl -certfile chain.pem -out chain.p7b
openssl crl2pkcs7 -nocrl -certfile chain.pem -outform DER -out chain-der.p7b
openssl x509 -in server.pem -outform DER | base64 -w 64 | sed 's/$/\r/' > bare-base64.cer
(printf '\xff\xfe'; sed 's/$/\r/' server.pem | iconv -f UTF-8 -t UTF-16LE) > utf16.cer
```
