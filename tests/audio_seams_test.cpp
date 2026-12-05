// SPDX-License-Identifier: MPL-2.0
// Seams S9, S10 and S23 on a host: NBT-AAD's voice prompts through NBT Manager's mixer (SpeechMix, a
// fake mixer on a loopback port standing for NBT_AUDIO_MIXER) and its microphone from the manager
// (MicUplink built with NBT_MIC_FEED, a socket pair standing for NBT_MIC_FD; the car's A2I library
// is a stub that counts calls and opens nothing), and its audioconn runs through the SDK (AudioRoute
// built with NBT_AUDIO_ROUTE_SDK, a script standing for audioconn). (This file is ours; it links NBT-AAD's PolyForm
// NC sources only in this test program.)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "a2i_client.h"
#include "audio/audio_route.hpp"
#include "audio/audio_route_sdk.hpp"
#include "audio/focus_volume_quiet.hpp"
#include "audio/mic_feed.hpp"
#include "audio/mic_uplink.hpp"
#include "audio/speech_mix.hpp"
#include "nbt/mic_wire.h"

// The daemon's instance lives in audio/speech_out.cpp, not linked here.
namespace nbt {
FocusVolumeQuiet& focusVolumeQuiet() {
  static FocusVolumeQuiet quiet;
  return quiet;
}
}  // namespace nbt

namespace {

#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      exit(1);                                                        \
    }                                                                 \
  } while (0)

uint64_t now_ms() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000u + static_cast<uint64_t>(ts.tv_nsec) / 1000000u;
}

// Polls `done` for up to `ms`.
template <typename F>
bool wait_for(F done, unsigned ms) {
  const uint64_t end = now_ms() + ms;
  while (!done()) {
    if (now_ms() >= end) return false;
    usleep(5000);
  }
  return true;
}

// --- the car's A2I library, a stub: nothing opens ---
int g_a2i_calls = 0;

}  // namespace

extern "C" {
int A2I_Client_Open(a2i_client_handle_t*, const a2i_client_config_t*) {
  ++g_a2i_calls;
  return -1;
}
int A2I_Client_Start(a2i_client_handle_t) {
  ++g_a2i_calls;
  return -1;
}
int A2I_Client_Stop(a2i_client_handle_t) {
  ++g_a2i_calls;
  return -1;
}
int A2I_Client_Close(a2i_client_handle_t*) {
  ++g_a2i_calls;
  return -1;
}
int A2I_Client_GetNotification(a2i_client_handle_t) {
  ++g_a2i_calls;
  return -1;
}
int A2I_Client_GetBuffer(a2i_client_handle_t, void**, size_t*) {
  ++g_a2i_calls;
  return -1;
}
int A2I_Client_Out_Write(a2i_client_handle_t, const void*, size_t, uint32_t) {
  ++g_a2i_calls;
  return -1;
}
const char* A2I_Client_GetErrorDescription(int) {
  return "stub";
}
}

namespace {

// --- a fake mixer that takes prompts ("NBTMIXP"): records each record, answers each end ---
struct Record {
  char type;
  std::vector<uint8_t> data;
};

struct FakeMixer {
  int listen_fd;
  int client;
  uint16_t port;
  pthread_mutex_t lock;
  std::vector<Record> records;
  bool hangup;  // close the connection at the next record
  int connections;
  bool focus;   // reports the navigation focus ('F'), as mixers since SDK 0.8 do
};
FakeMixer g_mixer;

bool read_all(int fd, void* out, size_t size) {
  uint8_t* p = static_cast<uint8_t*>(out);
  while (size) {
    const ssize_t n = recv(fd, p, size, 0);
    if (n <= 0) return false;
    p += n;
    size -= static_cast<size_t>(n);
  }
  return true;
}

void* serve(void*) {
  for (;;) {
    const int fd = accept(g_mixer.listen_fd, NULL, NULL);
    if (fd < 0) return NULL;
    char hello[8];
    if (!read_all(fd, hello, sizeof(hello)) || memcmp(hello, "NBTMIXP\n", 8) != 0) {
      close(fd);
      continue;
    }
    (void)send(fd, "NBTMIXP 1\n", 10, MSG_NOSIGNAL);
    pthread_mutex_lock(&g_mixer.lock);
    g_mixer.client = fd;
    ++g_mixer.connections;
    pthread_mutex_unlock(&g_mixer.lock);
    for (;;) {
      uint8_t header[4];
      if (!read_all(fd, header, sizeof(header))) break;
      Record r;
      r.type = static_cast<char>(header[0]);
      r.data.resize(header[2] | header[3] << 8);
      if (!r.data.empty() && !read_all(fd, &r.data[0], r.data.size())) break;
      pthread_mutex_lock(&g_mixer.lock);
      const bool hangup = g_mixer.hangup;
      g_mixer.hangup = false;
      if (!hangup) g_mixer.records.push_back(r);
      pthread_mutex_unlock(&g_mixer.lock);
      if (hangup) break;
      pthread_mutex_lock(&g_mixer.lock);
      const bool focus = g_mixer.focus;
      pthread_mutex_unlock(&g_mixer.lock);
      if (r.type == 'B' && focus) {  // asked, held
        const uint8_t asked[10] = {'F', 0, 1, 0, 1, 'F', 0, 1, 0, 2};
        (void)send(fd, asked, sizeof(asked), MSG_NOSIGNAL);
      }
      if (r.type == 'E' && focus) {  // being given back, none
        const uint8_t back[10] = {'F', 0, 1, 0, 3, 'F', 0, 1, 0, 0};
        (void)send(fd, back, sizeof(back), MSG_NOSIGNAL);
      }
      if (r.type == 'E') {  // played on the navigation prompter
        const uint8_t done[5] = {'D', 0, 1, 0, 1};
        (void)send(fd, done, sizeof(done), MSG_NOSIGNAL);
      }
    }
    close(fd);
  }
}

size_t record_count() {
  pthread_mutex_lock(&g_mixer.lock);
  const size_t n = g_mixer.records.size();
  pthread_mutex_unlock(&g_mixer.lock);
  return n;
}

void start_mixer() {
  pthread_mutex_init(&g_mixer.lock, NULL);
  g_mixer.listen_fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in a;
  memset(&a, 0, sizeof(a));
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  CHECK(bind(g_mixer.listen_fd, reinterpret_cast<struct sockaddr*>(&a), sizeof(a)) == 0);
  CHECK(listen(g_mixer.listen_fd, 4) == 0);
  socklen_t len = sizeof(a);
  CHECK(getsockname(g_mixer.listen_fd, reinterpret_cast<struct sockaddr*>(&a), &len) == 0);
  g_mixer.port = ntohs(a.sin_port);
  pthread_t t;
  CHECK(pthread_create(&t, NULL, &serve, NULL) == 0);
  pthread_detach(t);
  char address[32];
  snprintf(address, sizeof(address), "127.0.0.1:%u", g_mixer.port);
  setenv("NBT_AUDIO_MIXER", address, 1);
}

void test_prompts_through_the_mixer() {
  start_mixer();
  CHECK(!nbt::SpeechMix::on());
  CHECK(nbt::SpeechMix::init() && nbt::SpeechMix::on() && nbt::SpeechMix::takesPrompt());

  // One prompt: its format, its audio as sent (an odd byte left out), its end; the mixer's answer
  // counted.
  std::vector<uint8_t> pcm(1000);
  for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = static_cast<uint8_t>(i * 7);
  nbt::SpeechMix::state(true, 16000, 1);
  nbt::SpeechMix::frame(&pcm[0], 600);
  nbt::SpeechMix::frame(&pcm[600], 401);
  nbt::SpeechMix::state(false, 0, 0);
  CHECK(wait_for([] { return record_count() >= 4; }, 2000));
  pthread_mutex_lock(&g_mixer.lock);
  const std::vector<Record> got = g_mixer.records;
  pthread_mutex_unlock(&g_mixer.lock);
  CHECK(got.size() == 4 && got[0].type == 'B' && got[1].type == 'P' && got[2].type == 'P' &&
        got[3].type == 'E');
  const uint8_t begin[5] = {0x80, 0x3e, 0, 0, 1};  // 16000 Hz, mono
  CHECK(got[0].data.size() == 5 && memcmp(&got[0].data[0], begin, 5) == 0);
  CHECK(got[1].data.size() == 600 && got[2].data.size() == 400);
  CHECK(memcmp(&got[1].data[0], &pcm[0], 600) == 0 && memcmp(&got[2].data[0], &pcm[600], 400) == 0);
  CHECK(wait_for([] { return nbt::SpeechMix::counts().prompter == 1; }, 3000));
  CHECK(nbt::SpeechMix::counts().prompts == 1 && nbt::SpeechMix::counts().dropped == 0);

  // A mixer that reports no focus: the volume pill is quiet from the prompt's start until 1.5 s
  // after it is over, and never says "Navigation".
  CHECK(wait_for([] { return !nbt::focusVolumeQuiet().quiet(now_ms()); }, 3000));
  CHECK(!nbt::focusVolumeQuiet().routed());

  // No declared format: 16000 Hz mono; a frame of 6 KiB goes in two records.
  std::vector<uint8_t> big(6144, 0x11);
  nbt::SpeechMix::state(true, 0, 0);
  nbt::SpeechMix::frame(&big[0], big.size());
  nbt::SpeechMix::state(false, 0, 0);
  CHECK(wait_for([] { return record_count() >= 8; }, 2000));
  pthread_mutex_lock(&g_mixer.lock);
  CHECK(g_mixer.records[4].type == 'B' && memcmp(&g_mixer.records[4].data[0], begin, 5) == 0);
  CHECK(g_mixer.records[5].data.size() == 4096 && g_mixer.records[6].data.size() == 2048);
  pthread_mutex_unlock(&g_mixer.lock);

  // The mixer goes away mid-prompt: the rest of it is dropped, the connection made again at once,
  // and the next prompt reaches the new one whole.
  pthread_mutex_lock(&g_mixer.lock);
  g_mixer.hangup = true;
  g_mixer.records.clear();
  pthread_mutex_unlock(&g_mixer.lock);
  nbt::SpeechMix::state(true, 22050, 2);
  for (int i = 0; i < 20; ++i) {
    nbt::SpeechMix::frame(&pcm[0], 400);
    usleep(5000);
  }
  nbt::SpeechMix::state(false, 0, 0);
  CHECK(wait_for(
      [] {
        pthread_mutex_lock(&g_mixer.lock);
        const int n = g_mixer.connections;
        pthread_mutex_unlock(&g_mixer.lock);
        return n == 2 && nbt::SpeechMix::takesPrompt();
      },
      3000));
  pthread_mutex_lock(&g_mixer.lock);
  g_mixer.records.clear();
  pthread_mutex_unlock(&g_mixer.lock);
  nbt::SpeechMix::state(true, 16000, 1);
  nbt::SpeechMix::frame(&pcm[0], 200);
  nbt::SpeechMix::state(false, 0, 0);
  CHECK(wait_for([] { return record_count() >= 3; }, 2000));
  pthread_mutex_lock(&g_mixer.lock);
  CHECK(g_mixer.records.size() == 3 && g_mixer.records[0].type == 'B' &&
        g_mixer.records[1].type == 'P' && g_mixer.records[2].type == 'E');
  pthread_mutex_unlock(&g_mixer.lock);

  // The session ends mid-prompt: it ends at the mixer too, and frames before the next start are
  // dropped.
  pthread_mutex_lock(&g_mixer.lock);
  g_mixer.records.clear();
  pthread_mutex_unlock(&g_mixer.lock);
  nbt::SpeechMix::state(true, 16000, 1);
  nbt::SpeechMix::frame(&pcm[0], 200);
  nbt::SpeechMix::sessionEnded();
  const unsigned dropped = nbt::SpeechMix::counts().dropped;
  nbt::SpeechMix::frame(&pcm[0], 200);
  CHECK(nbt::SpeechMix::counts().dropped == dropped + 1);
  CHECK(wait_for([] { return record_count() >= 3; }, 2000));
  pthread_mutex_lock(&g_mixer.lock);
  CHECK(g_mixer.records.size() == 3 && g_mixer.records[2].type == 'E');
  pthread_mutex_unlock(&g_mixer.lock);

  // A mixer that reports the focus: quiet while it is asked for, "Navigation" while it is held
  // (the driver's steps shown), quiet again while it is given back and 1.5 s after.
  CHECK(wait_for([] { return !nbt::focusVolumeQuiet().quiet(now_ms()); }, 3000));
  pthread_mutex_lock(&g_mixer.lock);
  g_mixer.focus = true;
  g_mixer.records.clear();
  pthread_mutex_unlock(&g_mixer.lock);
  nbt::SpeechMix::state(true, 16000, 1);
  CHECK(nbt::focusVolumeQuiet().quiet(now_ms()));  // at once, before the mixer answers
  nbt::SpeechMix::frame(&pcm[0], 200);
  CHECK(wait_for([] { return nbt::focusVolumeQuiet().routed(); }, 2000));
  CHECK(wait_for([] { return !nbt::focusVolumeQuiet().quiet(now_ms()); }, 3000));  // held
  CHECK(nbt::focusVolumeQuiet().routed());
  const uint64_t ending = now_ms();
  nbt::SpeechMix::state(false, 0, 0);
  CHECK(wait_for([] { return !nbt::focusVolumeQuiet().routed(); }, 2000));
  CHECK(nbt::focusVolumeQuiet().quiet(now_ms()));  // the window after the focus went back
  CHECK(wait_for([] { return !nbt::focusVolumeQuiet().quiet(now_ms()); }, 3000));
  CHECK(now_ms() - ending >= 1400);

  nbt::SpeechMix::stop();
  CHECK(!nbt::SpeechMix::takesPrompt());
  printf("ok - prompts through the mixer\n");
}

// --- the microphone from the manager ---
pthread_mutex_t g_mic_lock = PTHREAD_MUTEX_INITIALIZER;
std::vector<uint8_t> g_mic;

void on_mic(const uint8_t* pcm, size_t size, void* user) {
  CHECK(user == &g_mic);
  pthread_mutex_lock(&g_mic_lock);
  g_mic.insert(g_mic.end(), pcm, pcm + size);
  pthread_mutex_unlock(&g_mic_lock);
}

size_t mic_bytes() {
  pthread_mutex_lock(&g_mic_lock);
  const size_t n = g_mic.size();
  pthread_mutex_unlock(&g_mic_lock);
  return n;
}

// The manager's side: a state, with `count` samples of `first`, first+1, ... when on.
void send_mic(int fd, bool on, unsigned reason, uint16_t rate, uint16_t count, int16_t first,
              uint32_t sequence) {
  uint8_t bytes[NBT_MIC_WIRE_MAX];
  nbt_mic_wire_header h;
  memset(&h, 0, sizeof(h));
  h.on = on ? 1 : 0;
  h.reason = static_cast<uint8_t>(reason);
  h.rate = rate;
  h.samples = count;
  h.sequence = sequence;
  CHECK(nbt_mic_wire_encode(&h, bytes, sizeof(bytes)) ==
        static_cast<int>(NBT_MIC_WIRE_HEADER_SIZE));
  for (uint16_t i = 0; i < count; ++i) {
    const uint16_t v = static_cast<uint16_t>(first + i);
    bytes[NBT_MIC_WIRE_HEADER_SIZE + 2 * i] = static_cast<uint8_t>(v);
    bytes[NBT_MIC_WIRE_HEADER_SIZE + 2 * i + 1] = static_cast<uint8_t>(v >> 8);
  }
  CHECK(send(fd, bytes, NBT_MIC_WIRE_HEADER_SIZE + 2u * count, 0) ==
        static_cast<ssize_t>(NBT_MIC_WIRE_HEADER_SIZE + 2u * count));
}

// The request the daemon sent: 1 on, 0 off, -1 none within a second.
int request(int fd) {
  struct pollfd p = {fd, POLLIN, 0};
  if (poll(&p, 1, 1000) != 1) return -1;
  uint8_t bytes[8];
  const ssize_t n = recv(fd, bytes, sizeof(bytes), 0);
  int on = -1;
  CHECK(n > 0 && nbt_mic_wire_request_decode(bytes, static_cast<size_t>(n), &on) == 0);
  return on;
}

void test_microphone_from_the_manager() {
  int pair[2];
  CHECK(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) == 0);
  char fd[8];
  snprintf(fd, sizeof(fd), "%d", pair[1]);
  setenv("NBT_MIC_FD", fd, 1);

  nbt::MicUplink mic(&on_mic, &g_mic);
  CHECK(mic.start());
  CHECK(request(pair[0]) == 1);
  // Off while Android Auto is not on screen, then on: the samples as sent.
  send_mic(pair[0], false, NBT_MIC_OFF_NOT_SHOWN, 0, 0, 0, 0);
  send_mic(pair[0], true, 0, 16000, 0, 0, 1);
  send_mic(pair[0], true, 0, 16000, 256, 100, 2);
  send_mic(pair[0], true, 0, 16000, 256, 356, 3);
  CHECK(wait_for([] { return mic_bytes() == 1024; }, 2000));
  pthread_mutex_lock(&g_mic_lock);
  for (size_t i = 0; i < 512; ++i)
    CHECK((g_mic[2 * i] | g_mic[2 * i + 1] << 8) == static_cast<int>(100 + i));
  pthread_mutex_unlock(&g_mic_lock);
  // Another rate than the phone's channel takes is dropped.
  send_mic(pair[0], true, 0, 8000, 128, 0, 4);
  usleep(100000);
  CHECK(mic_bytes() == 1024);
  // Stopped: let go at the manager, nothing more delivered; started again: asked again.
  mic.stop();
  CHECK(request(pair[0]) == 0);
  send_mic(pair[0], true, 0, 16000, 256, 0, 5);
  usleep(100000);
  CHECK(mic_bytes() == 1024);
  mic.stop();
  CHECK(request(pair[0]) == -1);  // once
  CHECK(mic.start());
  CHECK(request(pair[0]) == 1);
  send_mic(pair[0], true, 0, 16000, 64, 0, 6);
  CHECK(wait_for([] { return mic_bytes() == 1024 + 128; }, 2000));
  mic.stop();
  CHECK(g_a2i_calls == 0);  // the car's microphone never opened
  printf("ok - the microphone from the manager\n");
}

int g_granted = 0;
int g_removed = -1;

void granted(void*) { __sync_fetch_and_add(&g_granted, 1); }
void removed(void*, bool ran) { g_removed = ran ? 1 : 0; }

// What the fake audioconn was asked, one line per run.
std::string calls(const char* log) {
  std::string text;
  FILE* f = fopen(log, "r");
  if (!f) return text;
  char line[256];
  while (fgets(line, sizeof(line), f)) text += line;
  fclose(f);
  return text;
}

void test_audioconn_through_the_sdk() {
  std::string path;
  char op = 0;
  unsigned args[2] = {0, 0};
  int count = -1;
  CHECK(nbt::audiosdk::parse("/opt/mm/bin/audioconn -b 0x3a 0x1 2>&1", path, op, args, count));
  CHECK(path == "/opt/mm/bin/audioconn" && op == 'b' && count == 2 && args[0] == 0x3a && args[1] == 1);
  CHECK(nbt::audiosdk::parse("/x/audioconn -l 2>&1", path, op, args, count) && op == 'l' && count == 0);
  CHECK(!nbt::audiosdk::parse("/x/audioconn -b 0x3a", path, op, args, count));         // no 2>&1
  CHECK(!nbt::audiosdk::parse("/x/audioconn -b 0x3a -q 2>&1", path, op, args, count));  // a suffix
  CHECK(!nbt::audiosdk::parse("/x/audioconn -b 0x1 0x2 0x3 2>&1", path, op, args, count));

  char dir[] = "/tmp/aa-route-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  const std::string script = std::string(dir) + "/audioconn";
  const std::string log = std::string(dir) + "/calls";
  FILE* f = fopen(script.c_str(), "w");
  CHECK(f != NULL);
  fprintf(f, "#!/bin/sh\necho \"$* ld=$LD_PRELOAD\" >> '%s'\necho \"row $1\"\nexit 0\n", log.c_str());
  fclose(f);
  CHECK(chmod(script.c_str(), 0700) == 0);
  setenv("NBT_AUDIOCONN", script.c_str(), 1);
  setenv("NBT_AUDIOCONN_SUFFIX", " -q", 1);
  setenv("LD_PRELOAD", "libfake.so", 1);
  nbt::AudioRoute route;
  CHECK(route.configure());
  unsetenv("LD_PRELOAD");
  CHECK(route.buildFocus(0x3a, 0x1, granted, NULL, 0, false));
  CHECK(wait_for([] { return g_granted == 1; }, 3000));
  CHECK(route.removeFocus(0x3a, 0x1, removed, NULL));
  CHECK(wait_for([] { return g_removed >= 0; }, 3000));
  CHECK(g_removed == 1);
  CHECK(route.listConnections("test", 0));
  CHECK(wait_for([&] { return calls(log.c_str()).find("-l ld=") != std::string::npos; }, 3000));
  // No shell, no suffix, no LD_PRELOAD in the child.
  CHECK(calls(log.c_str()) == "-b 0x3a 0x1 ld=\n-r 0x3a 0x1 ld=\n-l ld=\n");
  unsetenv("NBT_AUDIOCONN");
  unsetenv("NBT_AUDIOCONN_SUFFIX");
  usleep(100000);  // the list's worker logs and ends
  unlink(log.c_str());
  unlink(script.c_str());
  rmdir(dir);
  printf("ok - audioconn through the SDK\n");
}

}  // namespace

int main() {
  test_prompts_through_the_mixer();
  test_microphone_from_the_manager();
  test_audioconn_through_the_sdk();
  printf("audio seams tests passed\n");
  return 0;
}
