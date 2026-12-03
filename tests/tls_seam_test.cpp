// SPDX-License-Identifier: MPL-2.0
// Seam S14 on a host: NBT-AAD's AACryptor on the SDK's TLS client, with the
// head unit certificate and key NBT-AAD carries, against an mbedTLS TLS 1.2
// server standing for the phone. A phone asks for that certificate and checks
// it; mbedTLS cannot parse its dates (UTC offsets), so the session runs with a
// stand-in that does not ask, and a second one checks the certificate goes out
// as NBT-AAD holds it.
// Records go through memory, in the pieces the session would carry. (This file
// is ours; it links NBT-AAD's PolyForm NC aa_cryptor.cpp only in this test.)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "aa_cryptor.hpp"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pem.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

namespace {

int g_failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                   \
    }                                                                 \
  } while (0)

std::string load(const char* name) {
  std::string path = std::string(getenv("NBT_TLS_TEST_DATA") ? getenv("NBT_TLS_TEST_DATA") : ".") + "/" + name;
  std::string text;
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) {
    fprintf(stderr, "cannot read %s\n", path.c_str());
    exit(2);
  }
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
  fclose(f);
  return text;
}

int urandom(void*, unsigned char* out, size_t len, size_t* olen) {
  FILE* f = fopen("/dev/urandom", "rb");
  *olen = f ? fread(out, 1, len, f) : 0;
  if (f) fclose(f);
  return *olen == len ? 0 : MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
}

struct Phone {
  mbedtls_ssl_context ssl;
  mbedtls_ssl_config conf;
  mbedtls_entropy_context entropy;
  mbedtls_ctr_drbg_context drbg;
  mbedtls_x509_crt cert;
  mbedtls_pk_context key;
  std::vector<uint8_t> in, out;
  size_t at;

  explicit Phone(bool ask_certificate) : at(0) {
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_x509_crt_init(&cert);
    mbedtls_pk_init(&key);
    const std::string c = load("server-rsa.pem"), k = load("server-rsa.key");
    CHECK(mbedtls_entropy_add_source(&entropy, &urandom, NULL, 32, MBEDTLS_ENTROPY_SOURCE_STRONG) == 0);
    CHECK(mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, NULL, 0) == 0);
    CHECK(mbedtls_x509_crt_parse(&cert, reinterpret_cast<const unsigned char*>(c.c_str()), c.size() + 1) == 0);
    CHECK(mbedtls_pk_parse_key(&key, reinterpret_cast<const unsigned char*>(k.c_str()), k.size() + 1, NULL, 0,
                               mbedtls_ctr_drbg_random, &drbg) == 0);
    CHECK(mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT) == 0);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_authmode(&conf, ask_certificate ? MBEDTLS_SSL_VERIFY_OPTIONAL : MBEDTLS_SSL_VERIFY_NONE);
    CHECK(mbedtls_ssl_conf_own_cert(&conf, &cert, &key) == 0);
    CHECK(mbedtls_ssl_setup(&ssl, &conf) == 0);
    mbedtls_ssl_set_bio(&ssl, this, &Phone::tx, &Phone::rx, NULL);
  }
  ~Phone() {
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
    mbedtls_x509_crt_free(&cert);
    mbedtls_pk_free(&key);
  }
  static int tx(void* self, const unsigned char* b, size_t n) {
    Phone* p = static_cast<Phone*>(self);
    p->out.insert(p->out.end(), b, b + n);
    return static_cast<int>(n);
  }
  static int rx(void* self, unsigned char* b, size_t n) {
    Phone* p = static_cast<Phone*>(self);
    const size_t left = p->in.size() - p->at;
    if (!left) return MBEDTLS_ERR_SSL_WANT_READ;
    if (n > left) n = left;
    memcpy(b, &p->in[p->at], n);
    p->at += n;
    return static_cast<int>(n);
  }
};

bool contains(const std::vector<uint8_t>& hay, const uint8_t* needle, size_t n) {
  for (size_t i = 0; i + n <= hay.size(); ++i)
    if (memcmp(&hay[i], needle, n) == 0) return true;
  return false;
}

}  // namespace

namespace nbt {
const char* aaHeadUnitCertPem();
}

/* A phone that asks for the certificate gets NBT-AAD's, byte for byte. */
void certificate_sent() {
  mbedtls_pem_context pem;
  mbedtls_pem_init(&pem);
  size_t used = 0, n = 0;
  CHECK(mbedtls_pem_read_buffer(&pem, "-----BEGIN CERTIFICATE-----", "-----END CERTIFICATE-----",
                                reinterpret_cast<const unsigned char*>(nbt::aaHeadUnitCertPem()), NULL, 0,
                                &used) == 0);
  const unsigned char* der = mbedtls_pem_get_buffer(&pem, &n);
  const std::vector<uint8_t> cert(der, der + n);
  mbedtls_pem_free(&pem);

  Phone phone(true);
  nbt::AACryptor cryptor;
  CHECK(cryptor.init());
  std::vector<uint8_t> flight, sent;
  CHECK(cryptor.startHandshake(flight));
  for (int round = 0; round < 4 && !flight.empty(); ++round) {
    sent.insert(sent.end(), flight.begin(), flight.end());
    phone.in.insert(phone.in.end(), flight.begin(), flight.end());
    mbedtls_ssl_handshake(&phone.ssl);
    std::vector<uint8_t> answer;
    answer.swap(phone.out);
    flight.clear();
    if (!answer.empty()) cryptor.processHandshakeData(&answer[0], answer.size(), flight);
  }
  CHECK(!cert.empty() && contains(sent, &cert[0], cert.size()));
  const char* ca = "Google Automotive Link";
  CHECK(contains(sent, reinterpret_cast<const uint8_t*>(ca), strlen(ca)));
}

int main() {
  certificate_sent();
  Phone phone(false);
  nbt::AACryptor cryptor;
  CHECK(cryptor.init());
  std::vector<uint8_t> hello;
  CHECK(cryptor.startHandshake(hello));
  CHECK(hello.size() > 40 && hello[0] == 0x16);  // a handshake record

  // The handshake, one flight at a time, as SSL handshake messages carry it.
  std::vector<uint8_t> to_phone = hello;
  int rc = MBEDTLS_ERR_SSL_WANT_READ;
  for (int round = 0; round < 10 && !(rc == 0 && cryptor.isHandshakeComplete()); ++round) {
    phone.in.insert(phone.in.end(), to_phone.begin(), to_phone.end());
    rc = mbedtls_ssl_handshake(&phone.ssl);
    CHECK(rc == 0 || rc == MBEDTLS_ERR_SSL_WANT_READ);
    std::vector<uint8_t> answer;
    answer.swap(phone.out);
    to_phone.clear();
    if (!answer.empty()) CHECK(cryptor.processHandshakeData(&answer[0], answer.size(), to_phone));
  }
  CHECK(rc == 0);
  CHECK(cryptor.isHandshakeComplete());

  // Head unit to phone: one encrypted frame.
  const char* frame = "\x00\x01 a control message";
  std::vector<uint8_t> sealed;
  CHECK(cryptor.encrypt(reinterpret_cast<const uint8_t*>(frame), 21, sealed));
  CHECK(cryptor.pendingOut() == 0);
  phone.in.insert(phone.in.end(), sealed.begin(), sealed.end());
  unsigned char got[64];
  CHECK(mbedtls_ssl_read(&phone.ssl, got, sizeof(got)) == 21);
  CHECK(memcmp(got, frame, 21) == 0);

  // Phone to head unit: a record split in two, as frames can arrive.
  const char* video = "video payload from the phone";
  CHECK(mbedtls_ssl_write(&phone.ssl, reinterpret_cast<const unsigned char*>(video), strlen(video)) ==
        static_cast<int>(strlen(video)));
  std::vector<uint8_t> rec;
  rec.swap(phone.out);
  std::vector<uint8_t> plain;
  CHECK(!cryptor.decrypt(&rec[0], 10, plain));  // not a whole record yet
  CHECK(strstr(cryptor.lastError(), "no whole record") != NULL);
  CHECK(cryptor.decrypt(&rec[10], rec.size() - 10, plain));
  CHECK(std::string(plain.begin(), plain.end()) == video);

  // A damaged record: the session fails and says why.
  CHECK(mbedtls_ssl_write(&phone.ssl, reinterpret_cast<const unsigned char*>(video), strlen(video)) > 0);
  rec.clear();
  rec.swap(phone.out);
  rec[rec.size() - 1] ^= 0x55;
  CHECK(!cryptor.decrypt(&rec[0], rec.size(), plain));
  CHECK(strstr(cryptor.lastError(), "read:") != NULL);

  // A new session after cleanup.
  cryptor.cleanup();
  CHECK(!cryptor.isHandshakeComplete());
  CHECK(cryptor.init());
  CHECK(cryptor.startHandshake(hello));

  if (g_failures) {
    fprintf(stderr, "tls seam: %d failures\n", g_failures);
    return 1;
  }
  printf("tls seam: ok\n");
  return 0;
}
