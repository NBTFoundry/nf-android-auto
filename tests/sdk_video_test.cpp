// SPDX-License-Identifier: MPL-2.0
// Seam S7 on the host: NBT-AAD's video through the SDK's decoder (third_party/nbt-aad, src/video_sdk.cpp), its
// records written as the head unit would get them (NBT_VIDEO_CAPTURE).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "video_mdev.hpp"  // the SDK's record layout
#include "video_sdk.hpp"

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                   \
        }                                                              \
    } while (0)

namespace {

typedef std::vector<uint8_t> Bytes;

Bytes nal(int type, size_t payload) {
    Bytes b;
    const uint8_t start[] = {0, 0, 0, 1, static_cast<uint8_t>(0x60 | type)};
    b.insert(b.end(), start, start + sizeof(start));
    for (size_t i = 0; i < payload; ++i) b.push_back(static_cast<uint8_t>(0x10 + i % 0x70));
    return b;
}

struct Record {
    uint32_t code;
    Bytes payload;
};

std::vector<Record> records(const std::string& path) {
    std::vector<Record> out;
    FILE* in = fopen(path.c_str(), "rb");
    CHECK(in != NULL);
    nbt::app::MdevHeader h;
    while (fread(&h, sizeof(h), 1, in) == 1) {
        Record r;
        r.code = h.code;
        r.payload.resize(h.length);
        CHECK(!h.length || fread(&r.payload[0], h.length, 1, in) == 1);
        out.push_back(r);
    }
    fclose(in);
    return out;
}

std::string capture() {
    char path[] = "/tmp/nbt-sdk-video-XXXXXX";
    const int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    setenv("NBT_VIDEO_CAPTURE", path, 1);
    return path;
}

nbt::app::MdevFormat format_of(const Record& r) {
    nbt::app::MdevFormat f;
    CHECK(r.code == nbt::app::kMdevFormat && r.payload.size() == sizeof(f));
    memcpy(&f, &r.payload[0], sizeof(f));
    return f;
}

// NBT_VIDEO_DECODER: the SDK's unless "aad".
void test_wanted() {
    unsetenv("NBT_VIDEO_DECODER");
    CHECK(nbt::SdkVideo::wanted());
    setenv("NBT_VIDEO_DECODER", "aad", 1);
    CHECK(!nbt::SdkVideo::wanted());
    setenv("NBT_VIDEO_DECODER", "sdk", 1);
    CHECK(nbt::SdkVideo::wanted());
    unsetenv("NBT_VIDEO_DECODER");
}

// A session: the phone's SPS/PPS before the decoder opens, its pictures from the first keyframe, a new session from
// its own keyframe.
void test_session() {
    unsetenv("NBT_VID_RES");   // 1280x720
    unsetenv("NBT_VID_FPS");   // declared at 60
    const std::string path = capture();
    nbt::SdkVideo v;
    Bytes sets = nal(7, 9);
    const Bytes pps = nal(8, 3);
    sets.insert(sets.end(), pps.begin(), pps.end());
    CHECK(v.config(&sets[0], sets.size()));   // kept for open()
    bool waiting = false;
    const Bytes p = nal(1, 50), idr = nal(5, 60);
    CHECK(v.frame(&p[0], p.size(), &waiting) == nbt::SdkVideo::kClosed && !waiting);
    CHECK(!v.open(1282, 1440, 540, std::string(nbt::app::kVideoGroupMax + 1, 'g').c_str()));
    CHECK(v.open(1282, 1440, 540, "cpvideogrp4242") && v.isOpen() && !v.lost());
    CHECK(v.open(1282, 1440, 540, "cpvideogrp4242"));   // already
    CHECK(v.frame(&p[0], p.size(), &waiting) == nbt::SdkVideo::kDropped && waiting);
    CHECK(v.frame(&idr[0], idr.size(), &waiting) == nbt::SdkVideo::kTaken && !waiting);
    CHECK(v.frame(&p[0], p.size(), &waiting) == nbt::SdkVideo::kTaken && !waiting);
    v.restart();
    CHECK(v.frame(&p[0], p.size(), &waiting) == nbt::SdkVideo::kDropped && waiting);
    CHECK(v.frame(&idr[0], idr.size(), &waiting) == nbt::SdkVideo::kTaken && !waiting);
    v.close();
    CHECK(!v.isOpen() && !v.lost());
    CHECK(v.frame(&p[0], p.size(), &waiting) == nbt::SdkVideo::kClosed);
    unsetenv("NBT_VIDEO_CAPTURE");

    const std::vector<Record> r = records(path);
    unlink(path.c_str());
    // reset, format, the sets, the keyframe (the sets in front), a picture, the next session's keyframe
    CHECK(r.size() == 6);
    CHECK(r[0].code == nbt::app::kMdevReset);
    const nbt::app::MdevFormat f = format_of(r[1]);
    CHECK(f.width == 1280 && f.height == 720 && f.fps == 60);
    CHECK(r[2].code == nbt::app::kMdevConfig && r[2].payload == sets);
    CHECK(r[3].code == nbt::app::kMdevPacket && r[3].payload.size() == 8 + sets.size() + idr.size());
    CHECK(r[4].code == nbt::app::kMdevPacket && r[4].payload.size() == 8 + p.size());
    CHECK(r[5].code == nbt::app::kMdevPacket && r[5].payload.size() == 8 + sets.size() + idr.size());
}

// The video setting's canvas and rate.
void test_canvas() {
    setenv("NBT_VID_RES", "1", 1);   // 800x480
    setenv("NBT_VID_FPS", "30", 1);
    const std::string path = capture();
    nbt::SdkVideo v;
    CHECK(v.open(1282, 1280, 480, "cpvideogrp1"));
    v.close();
    unsetenv("NBT_VIDEO_CAPTURE");
    unsetenv("NBT_VID_RES");
    unsetenv("NBT_VID_FPS");
    const std::vector<Record> r = records(path);
    unlink(path.c_str());
    CHECK(r.size() == 2);
    const nbt::app::MdevFormat f = format_of(r[1]);
    CHECK(f.width == 800 && f.height == 480 && f.fps == 30);
}

// The pipeline goes away (here: its input cannot be written): the next frame finds it gone, and reopen() builds it
// again where it was.
void test_lost() {
    setenv("NBT_VIDEO_CAPTURE", "/dev/full", 1);
    nbt::SdkVideo v;
    CHECK(v.open(1282, 1440, 540, "cpvideogrp7"));
    const Bytes idr = nal(5, 60);
    bool waiting = false;
    nbt::SdkVideo::Frame f = nbt::SdkVideo::kTaken;
    for (int i = 0; i < 500 && f != nbt::SdkVideo::kClosed; ++i) {
        f = v.frame(&idr[0], idr.size(), &waiting);
        usleep(2000);
    }
    CHECK(f == nbt::SdkVideo::kClosed && v.lost() && !v.isOpen());
    const std::string path = capture();
    CHECK(v.reopen() && v.isOpen() && !v.lost());
    CHECK(!v.reopen());   // not lost
    CHECK(v.frame(&idr[0], idr.size(), &waiting) == nbt::SdkVideo::kTaken);
    v.close();
    unsetenv("NBT_VIDEO_CAPTURE");
    const std::vector<Record> r = records(path);
    unlink(path.c_str());
    CHECK(r.size() == 3 && r[2].code == nbt::app::kMdevPacket);
}

} // namespace

int main() {
    test_wanted();
    test_session();
    test_canvas();
    test_lost();
    printf("sdk-video-test: OK\n");
    return 0;
}
