#include "services/BarDbusService.hpp"

#include <systemd/sd-bus.h>

namespace lbar {

namespace {

int setExternalHiddenMethod(sd_bus_message *m, void *userdata,
                            sd_bus_error *retError) {
  auto *self = static_cast<BarDbusService *>(userdata);
  int hidden = 0;
  int r = sd_bus_message_read(m, "b", &hidden);
  if (r < 0)
    return r;
  if (self)
    self->setExternalHidden(hidden != 0);
  (void)retError;
  return sd_bus_reply_method_return(m, "");
}

int getExternalHiddenMethod(sd_bus_message *m, void *userdata,
                            sd_bus_error *retError) {
  auto *self = static_cast<BarDbusService *>(userdata);
  int hidden = (self && self->externalHidden()) ? 1 : 0;
  (void)retError;
  return sd_bus_reply_method_return(m, "b", hidden);
}

const sd_bus_vtable kBarVTable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("SetExternalHidden", "b", "", setExternalHiddenMethod,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetExternalHidden", "", "b", getExternalHiddenMethod,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

} // namespace

BarDbusService::~BarDbusService() { shutdown(); }

bool BarDbusService::init() {
  shutdown();
  if (sd_bus_open_user(&bus_) < 0 || !bus_) {
    bus_ = nullptr;
    return false;
  }
  int r = sd_bus_add_object_vtable(bus_, &vtableSlot_, kObjectPath,
                                   kInterfaceName, kBarVTable, this);
  if (r < 0) {
    shutdown();
    return false;
  }
  r = sd_bus_request_name(
      bus_, kServiceName,
      SD_BUS_NAME_REPLACE_EXISTING | SD_BUS_NAME_ALLOW_REPLACEMENT);
  if (r < 0) {
    shutdown();
    return false;
  }
  nameRequested_ = true;
  sd_bus_flush(bus_);
  return true;
}

void BarDbusService::shutdown() {
  if (vtableSlot_) {
    sd_bus_slot_unref(vtableSlot_);
    vtableSlot_ = nullptr;
  }
  if (bus_) {
    if (nameRequested_) {
      sd_bus_release_name(bus_, kServiceName);
      nameRequested_ = false;
    }
    sd_bus_flush_close_unref(bus_);
    bus_ = nullptr;
  }
}

int BarDbusService::busFd() const { return bus_ ? sd_bus_get_fd(bus_) : -1; }

void BarDbusService::processBusEvents() {
  if (!bus_)
    return;
  while (sd_bus_process(bus_, nullptr) > 0) {
  }
  sd_bus_flush(bus_);
}

void BarDbusService::setExternalHidden(bool hidden) {
  if (externalHidden_ == hidden)
    return;
  externalHidden_ = hidden;
  if (onExternalHiddenChanged)
    onExternalHiddenChanged(hidden);
}

int BarDbusService::onSetExternalHidden(sd_bus_message *m, void *userdata,
                                        void *retError) {
  return setExternalHiddenMethod(m, userdata,
                                 static_cast<sd_bus_error *>(retError));
}

int BarDbusService::onGetExternalHidden(sd_bus_message *m, void *userdata,
                                        void *retError) {
  return getExternalHiddenMethod(m, userdata,
                                 static_cast<sd_bus_error *>(retError));
}

} // namespace lbar
