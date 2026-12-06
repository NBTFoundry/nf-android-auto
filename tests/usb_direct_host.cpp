// SPDX-License-Identifier: MPL-2.0
// Copyright (c) 2026 NBTFoundry
// NBT-AAD's UsbDirect on a host (tests/usb_managed_test.cpp) with seam S16's hooks: what
// usb_direct.cpp's host stubs would be, kept here so that NBT-AAD's own stubs stay as they are.
// Every method a newer NBT-AAD adds to usb_direct.hpp needs a line here (the test then fails to link).
#include "usb_direct.hpp"
#include "usb_aoap.hpp"
#include "usb_managed.hpp"
#include <stdio.h>

namespace nbt {

UsbDirect::UsbDirect() : conn_(NULL), connected_s_(0), switch_s_(0), claim_(NULL) { pthread_mutex_init(&mu_, NULL); }
UsbDirect::~UsbDirect() { pthread_mutex_destroy(&mu_); }
bool UsbDirect::start() {
    NBT_USB_MANAGED_HOOK(UsbManaged::start(this));
    aoap::usbLog("[UsbDirect] needs QNX io-usb: not available here\n");
    return false;
}
void UsbDirect::stop() {}
std::vector<std::string> UsbDirect::accessories(double) {
    NBT_USB_MANAGED_HOOK(UsbManaged::accessories());
    return std::vector<std::string>();
}
UsbDirectLink* UsbDirect::open(const std::string& key) {
    NBT_USB_MANAGED_HOOK(UsbManaged::open(this, key));
    return NULL;
}
bool UsbDirect::resetDevice(const std::string& key) {
    NBT_USB_MANAGED_HOOK(UsbManaged::resetDevice(key));
    return false;
}
bool UsbDirect::takePresentAtStart(const std::string& key) {
    NBT_USB_MANAGED_HOOK(UsbManaged::takePresentAtStart(key));
    return false;
}
void UsbDirect::noteSwitchSent() {}
int UsbDirect::switchPhones(const aoap::Identity&, double min_age_s) {
    NBT_USB_MANAGED_HOOK(UsbManaged::switchPhones(min_age_s));
    return 0;
}
int UsbDirect::pendingPhones() { return 0; }   // the manager switches phones (seam S16)
bool UsbDirect::claimAoapDriver() {
    NBT_USB_MANAGED_HOOK(UsbManaged::driverClaimed());
    return false;
}
void UsbDirect::releaseAoapDriver() {}
int UsbDirect::stopAoapDriver() { return 0; }
void UsbDirect::inserted(const void*) {}
void UsbDirect::removed(const void*) {}
void UsbDirect::released(UsbDirectLink*) {}

#ifdef NBT_USB_MANAGED   // NBTFoundry seam S16: a link through NBT Manager holds no io-usb resource
UsbDirectLink::UsbDirectLink(UsbDirect* owner, const std::string& key, struct usbd_device* dev)
    : owner_(owner), key_(key), dev_(dev), in_(NULL), out_(NULL), max_packet_out_(512), cb_(NULL), user_(NULL),
      aborting_(false), ended_(false), rx_out_(0), next_submit_(0), next_deliver_(0), tx_urb_(NULL), tx_buf_(NULL),
      tx_busy_(false), tx_done_(false), tx_ok_(false), zlp_ok_(true) {
    why_[0] = 0;
    pthread_mutex_init(&mu_, NULL);
    pthread_cond_init(&cv_, NULL);
}
UsbDirectLink::~UsbDirectLink() {
    pthread_cond_destroy(&cv_);
    pthread_mutex_destroy(&mu_);
}
#endif
bool UsbDirectLink::startRx(UsbRxCallback cb, void* user) {
    NBT_USB_MANAGED_HOOK(UsbManaged::startRx(this, cb, user));
    return false;
}
bool UsbDirectLink::write(const uint8_t* p, size_t n) {
    NBT_USB_MANAGED_HOOK(UsbManaged::write(this, p, n));
    return false;
}
void UsbDirectLink::abort() { NBT_USB_MANAGED_HOOK(UsbManaged::abort(this)); }
const char* UsbDirectLink::why() {
    NBT_USB_MANAGED_HOOK(UsbManaged::why(this));
    return "no io-usb";
}
void UsbDirectLink::close() { NBT_USB_MANAGED_HOOK(UsbManaged::close(this)); }

} // namespace nbt
