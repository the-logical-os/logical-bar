#pragma once

#include <functional>

struct sd_bus;
struct sd_bus_message;
struct sd_bus_slot;

namespace lbar {

class BarDbusService {
public:
  static constexpr const char *kServiceName = "org.logical.Bar";
  static constexpr const char *kObjectPath = "/org/logical/Bar";
  static constexpr const char *kInterfaceName = "org.logical.Bar";

  BarDbusService() = default;
  ~BarDbusService();
  BarDbusService(const BarDbusService &) = delete;
  BarDbusService &operator=(const BarDbusService &) = delete;

  bool init();
  void shutdown();
  int busFd() const;
  void processBusEvents();

  bool externalHidden() const { return externalHidden_; }
  void setExternalHidden(bool hidden);

  std::function<void(bool)> onExternalHiddenChanged;

private:
  static int onSetExternalHidden(sd_bus_message *m, void *userdata,
                                 void *retError);
  static int onGetExternalHidden(sd_bus_message *m, void *userdata,
                                 void *retError);

  sd_bus *bus_ = nullptr;
  sd_bus_slot *vtableSlot_ = nullptr;
  bool nameRequested_ = false;
  bool externalHidden_ = false;
};

} // namespace lbar
