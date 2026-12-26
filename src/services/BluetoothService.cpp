#include "services/BluetoothService.hpp"
#include "core/Types.hpp"

#include <systemd/sd-bus.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>

namespace lbar {

namespace {

std::mutex gBtBusMutex;
sd_bus *gBtSystemBus = nullptr;

sd_bus *acquireBtSystemBus() {
  if (!gBtSystemBus) {
    if (sd_bus_open_system(&gBtSystemBus) < 0 || !gBtSystemBus) {
      gBtSystemBus = nullptr;
      return nullptr;
    }
    sd_bus_set_method_call_timeout(gBtSystemBus, 3000000ULL);
  }
  return gBtSystemBus;
}

void resetBtSystemBus() {
  if (gBtSystemBus) {
    sd_bus_unref(gBtSystemBus);
    gBtSystemBus = nullptr;
  }
}

} // namespace

BluetoothService::BluetoothService(ProcessRunner &runner) : runner_(runner) {}
BluetoothService::~BluetoothService() { *alive_ = false; }

void BluetoothService::init() {
  refresh();
  nextPollMs_ = steadyNowMs() + 5000;
}

void BluetoothService::refresh() {
  if (inFlight_)
    return;
  inFlight_ = true;
  auto alive = alive_;
  auto next = std::make_shared<BluetoothState>();
  auto ok = std::make_shared<bool>(false);

  runner_.runJob(
      [next, ok]() {
        std::lock_guard<std::mutex> lock(gBtBusMutex);
        sd_bus *bus = acquireBtSystemBus();
        if (!bus)
          return;

        sd_bus_message *reply = nullptr;
        if (sd_bus_call_method(bus, "org.bluez", "/",
                               "org.freedesktop.DBus.ObjectManager",
                               "GetManagedObjects", nullptr, &reply, "") < 0) {
          resetBtSystemBus();
          return;
        }

        if (sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}") >= 0) {
          while (sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}") > 0) {
            const char *objPath = nullptr;
            sd_bus_message_read(reply, "o", &objPath);
            if (sd_bus_message_enter_container(reply, 'a', "{sa{sv}}") >= 0) {
              bool hasDevice = false;
              bool hasBattery = false;
              int batteryPct = -1;
              BluetoothDeviceInfo dev;
              dev.path = objPath ? objPath : "";
              while (sd_bus_message_enter_container(reply, 'e', "sa{sv}") > 0) {
                const char *iface = nullptr;
                sd_bus_message_read(reply, "s", &iface);
                if (iface && std::strcmp(iface, "org.bluez.Adapter1") == 0) {
                  next->available = true;
                  if (next->adapterPath.empty() && objPath)
                    next->adapterPath = objPath;
                  if (sd_bus_message_enter_container(reply, 'a', "{sv}") >= 0) {
                    while (sd_bus_message_enter_container(reply, 'e', "sv") >
                           0) {
                      const char *prop = nullptr;
                      sd_bus_message_read(reply, "s", &prop);
                      if (prop && std::strcmp(prop, "Powered") == 0) {
                        int b = 0;
                        if (sd_bus_message_read(reply, "v", "b", &b) > 0)
                          next->enabled = (b != 0);
                        else
                          sd_bus_message_skip(reply, "v");
                      } else if (prop &&
                                 std::strcmp(prop, "Discovering") == 0) {
                        int b = 0;
                        if (sd_bus_message_read(reply, "v", "b", &b) > 0)
                          next->discovering = (b != 0);
                        else
                          sd_bus_message_skip(reply, "v");
                      } else {
                        sd_bus_message_skip(reply, "v");
                      }
                      sd_bus_message_exit_container(reply);
                    }
                    sd_bus_message_exit_container(reply);
                  }
                } else if (iface &&
                           std::strcmp(iface, "org.bluez.Device1") == 0) {
                  hasDevice = true;
                  if (sd_bus_message_enter_container(reply, 'a', "{sv}") >= 0) {
                    while (sd_bus_message_enter_container(reply, 'e', "sv") >
                           0) {
                      const char *prop = nullptr;
                      sd_bus_message_read(reply, "s", &prop);
                      if (!prop) {
                        sd_bus_message_skip(reply, "v");
                      } else if (std::strcmp(prop, "Name") == 0 ||
                                 std::strcmp(prop, "Alias") == 0) {
                        const char *s = nullptr;
                        if (sd_bus_message_read(reply, "v", "s", &s) > 0 && s) {
                          if (dev.name.empty() ||
                              std::strcmp(prop, "Alias") == 0)
                            dev.name = s;
                        } else {
                          sd_bus_message_skip(reply, "v");
                        }
                      } else if (std::strcmp(prop, "Address") == 0) {
                        const char *s = nullptr;
                        if (sd_bus_message_read(reply, "v", "s", &s) > 0 && s)
                          dev.address = s;
                        else
                          sd_bus_message_skip(reply, "v");
                      } else if (std::strcmp(prop, "Icon") == 0) {
                        const char *s = nullptr;
                        if (sd_bus_message_read(reply, "v", "s", &s) > 0 && s)
                          dev.icon = s;
                        else
                          sd_bus_message_skip(reply, "v");
                      } else if (std::strcmp(prop, "Paired") == 0) {
                        int b = 0;
                        if (sd_bus_message_read(reply, "v", "b", &b) > 0)
                          dev.paired = (b != 0);
                        else
                          sd_bus_message_skip(reply, "v");
                      } else if (std::strcmp(prop, "Trusted") == 0) {
                        int b = 0;
                        if (sd_bus_message_read(reply, "v", "b", &b) > 0)
                          dev.trusted = (b != 0);
                        else
                          sd_bus_message_skip(reply, "v");
                      } else if (std::strcmp(prop, "Connected") == 0) {
                        int b = 0;
                        if (sd_bus_message_read(reply, "v", "b", &b) > 0)
                          dev.connected = (b != 0);
                        else
                          sd_bus_message_skip(reply, "v");
                      } else {
                        sd_bus_message_skip(reply, "v");
                      }
                      sd_bus_message_exit_container(reply);
                    }
                    sd_bus_message_exit_container(reply);
                  }
                } else if (iface &&
                           std::strcmp(iface, "org.bluez.Battery1") == 0) {
                  if (sd_bus_message_enter_container(reply, 'a', "{sv}") >= 0) {
                    while (sd_bus_message_enter_container(reply, 'e', "sv") >
                           0) {
                      const char *prop = nullptr;
                      sd_bus_message_read(reply, "s", &prop);
                      if (prop && std::strcmp(prop, "Percentage") == 0) {
                        uint8_t pct = 0;
                        if (sd_bus_message_read(reply, "v", "y", &pct) > 0) {
                          batteryPct = static_cast<int>(pct);
                          hasBattery = true;
                        } else {
                          sd_bus_message_skip(reply, "v");
                        }
                      } else {
                        sd_bus_message_skip(reply, "v");
                      }
                      sd_bus_message_exit_container(reply);
                    }
                    sd_bus_message_exit_container(reply);
                  }
                } else {
                  sd_bus_message_skip(reply, "a{sv}");
                }
                sd_bus_message_exit_container(reply);
              }
              if (hasDevice && (!dev.name.empty() || !dev.address.empty())) {
                if (hasBattery)
                  dev.batteryPct = batteryPct;
                if (dev.name.empty())
                  dev.name = dev.address;
                if (dev.connected) {
                  next->connected = true;
                  if (next->firstActiveDeviceName.empty())
                    next->firstActiveDeviceName = dev.name;
                }
                next->devices.push_back(std::move(dev));
              }
              sd_bus_message_exit_container(reply);
            }
            sd_bus_message_exit_container(reply);
          }
          sd_bus_message_exit_container(reply);
        }
        sd_bus_message_unref(reply);

        std::sort(next->devices.begin(), next->devices.end(),
                  [](const BluetoothDeviceInfo &a,
                     const BluetoothDeviceInfo &b) {
                    if (a.connected != b.connected)
                      return a.connected;
                    if (a.paired != b.paired)
                      return a.paired;
                    if (a.trusted != b.trusted)
                      return a.trusted;
                    return toLowerCopy(a.name) < toLowerCopy(b.name);
                  });
        *ok = true;
      },
      [this, alive, next, ok]() {
        if (!*alive)
          return;
        inFlight_ = false;
        if (*ok) {
          next->busyDevicePath = state_.busyDevicePath;
          next->busyAction = state_.busyAction;
          bool changed =
              (state_.available != next->available ||
               state_.enabled != next->enabled ||
               state_.discovering != next->discovering ||
               state_.connected != next->connected ||
               state_.adapterPath != next->adapterPath ||
               state_.firstActiveDeviceName != next->firstActiveDeviceName ||
               state_.devices.size() != next->devices.size());
          if (!changed) {
            for (size_t i = 0; i < state_.devices.size(); ++i) {
              const auto &a = state_.devices[i];
              const auto &b = next->devices[i];
              if (a.path != b.path || a.name != b.name ||
                  a.address != b.address || a.icon != b.icon ||
                  a.paired != b.paired || a.trusted != b.trusted ||
                  a.connected != b.connected ||
                  a.batteryPct != b.batteryPct) {
                changed = true;
                break;
              }
            }
          }
          state_ = std::move(*next);
          if (changed && onChanged)
            onChanged();
        }
      });
}

void BluetoothService::setEnabled(bool enabled) {
  if (state_.adapterPath.empty())
    return;
  std::string adapterPath = state_.adapterPath;
  state_.enabled = enabled;
  if (onChanged)
    onChanged();
  runner_.runJob(
      [adapterPath, enabled]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 3000000ULL);
        sd_bus_set_property(bus, "org.bluez", adapterPath.c_str(),
                            "org.bluez.Adapter1", "Powered", nullptr, "b",
                            enabled ? 1 : 0);
        sd_bus_unref(bus);
      },
      nullptr);
}

void BluetoothService::toggleEnabled() { setEnabled(!state_.enabled); }

void BluetoothService::setDiscovering(bool discovering) {
  if (state_.adapterPath.empty())
    return;
  std::string adapterPath = state_.adapterPath;
  state_.discovering = discovering;
  if (onChanged)
    onChanged();
  runner_.runJob(
      [adapterPath, discovering]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 3000000ULL);
        sd_bus_call_method(bus, "org.bluez", adapterPath.c_str(),
                           "org.bluez.Adapter1",
                           discovering ? "StartDiscovery" : "StopDiscovery",
                           nullptr, nullptr, "");
        sd_bus_unref(bus);
      },
      nullptr);
}

void BluetoothService::setFastPoll(bool fast) {
  fastPoll_ = fast;
  uint64_t interval = fast ? 2000 : 5000;
  uint64_t target = steadyNowMs() + interval;
  if (target < nextPollMs_)
    nextPollMs_ = target;
}

void BluetoothService::toggleConnect(const std::string &devicePath,
                                     bool connect) {
  auto alive = alive_;
  state_.busyDevicePath = devicePath;
  state_.busyAction = connect ? "Connecting…" : "Disconnecting…";
  if (onChanged)
    onChanged();
  runner_.runJob(
      [devicePath, connect]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 3000000ULL);
        sd_bus_set_method_call_timeout(bus, 10000000ULL);
        sd_bus_call_method(bus, "org.bluez", devicePath.c_str(),
                           "org.bluez.Device1",
                           connect ? "Connect" : "Disconnect", nullptr, nullptr,
                           "");
        sd_bus_unref(bus);
      },
      [this, alive, devicePath]() {
        if (!*alive)
          return;
        if (state_.busyDevicePath == devicePath) {
          state_.busyDevicePath.clear();
          state_.busyAction.clear();
        }
        refresh();
        if (onChanged)
          onChanged();
      });
}

void BluetoothService::pairAndConnect(const std::string &devicePath) {
  auto alive = alive_;
  state_.busyDevicePath = devicePath;
  state_.busyAction = "Pairing…";
  if (onChanged)
    onChanged();
  runner_.runJob(
      [devicePath]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 3000000ULL);
        sd_bus_set_method_call_timeout(bus, 15000000ULL);
        sd_bus_call_method(bus, "org.bluez", devicePath.c_str(),
                           "org.bluez.Device1", "Pair", nullptr, nullptr, "");
        sd_bus_set_property(bus, "org.bluez", devicePath.c_str(),
                            "org.bluez.Device1", "Trusted", nullptr, "b", 1);
        sd_bus_set_method_call_timeout(bus, 10000000ULL);
        sd_bus_call_method(bus, "org.bluez", devicePath.c_str(),
                           "org.bluez.Device1", "Connect", nullptr, nullptr,
                           "");
        sd_bus_unref(bus);
      },
      [this, alive, devicePath]() {
        if (!*alive)
          return;
        if (state_.busyDevicePath == devicePath) {
          state_.busyDevicePath.clear();
          state_.busyAction.clear();
        }
        refresh();
        if (onChanged)
          onChanged();
      });
}

void BluetoothService::forgetDevice(const std::string &devicePath) {
  auto alive = alive_;
  std::string adapterPath = state_.adapterPath;
  if (adapterPath.empty()) {
    size_t pos = devicePath.find("/dev_");
    adapterPath = (pos != std::string::npos) ? devicePath.substr(0, pos)
                                             : "/org/bluez/hci0";
  }
  state_.busyDevicePath = devicePath;
  state_.busyAction = "Removing…";
  if (onChanged)
    onChanged();
  runner_.runJob(
      [adapterPath, devicePath]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 3000000ULL);
        sd_bus_set_method_call_timeout(bus, 10000000ULL);
        sd_bus_call_method(bus, "org.bluez", adapterPath.c_str(),
                           "org.bluez.Adapter1", "RemoveDevice", nullptr,
                           nullptr, "o", devicePath.c_str());
        sd_bus_unref(bus);
      },
      [this, alive, devicePath]() {
        if (!*alive)
          return;
        if (state_.busyDevicePath == devicePath) {
          state_.busyDevicePath.clear();
          state_.busyAction.clear();
        }
        refresh();
        if (onChanged)
          onChanged();
      });
}

void BluetoothService::setTrusted(const std::string &devicePath, bool trusted) {
  auto alive = alive_;
  runner_.runJob(
      [devicePath, trusted]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_system(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, 3000000ULL);
        sd_bus_set_property(bus, "org.bluez", devicePath.c_str(),
                            "org.bluez.Device1", "Trusted", nullptr, "b",
                            trusted ? 1 : 0);
        sd_bus_unref(bus);
      },
      [this, alive]() {
        if (!*alive)
          return;
        refresh();
      });
}

void BluetoothService::tick(uint64_t nowMs) {
  if (nowMs >= nextPollMs_) {
    nextPollMs_ = nowMs + (fastPoll_ ? 2000 : 5000);
    refresh();
  }
}

uint64_t BluetoothService::nextWakeupMs(uint64_t nowMs) const {
  return (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
}

} // namespace lbar
