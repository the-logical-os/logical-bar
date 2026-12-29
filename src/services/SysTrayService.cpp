#include "services/SysTrayService.hpp"
#include "core/Types.hpp"

#include <systemd/sd-bus.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace lbar {

namespace {

constexpr uint64_t kBusCallTimeoutUsec = 400000;

struct RawPixmap {
  int w = 0;
  int h = 0;
  std::vector<uint32_t> argb; // premultiplied CAIRO_FORMAT_ARGB32
};

struct RawTrayItem {
  TrayItemInfo info;
  RawPixmap pixmap;
};

RawPixmap readBestIconPixmapRaw(sd_bus *bus, const char *dest, const char *path,
                                const char *iface, const char *propName) {
  RawPixmap out;
  sd_bus_message *msg = nullptr;
  if (sd_bus_get_property(bus, dest, path, iface, propName, nullptr, &msg,
                          "a(iiay)") < 0) {
    return out;
  }
  int bestScore = 999999;
  if (sd_bus_message_enter_container(msg, 'a', "(iiay)") >= 0) {
    while (sd_bus_message_enter_container(msg, 'r', "iiay") > 0) {
      int32_t w = 0, h = 0;
      const void *bytes = nullptr;
      size_t len = 0;
      if (sd_bus_message_read(msg, "ii", &w, &h) >= 0 &&
          sd_bus_message_read_array(msg, 'y', &bytes, &len) >= 0 && w > 0 &&
          h > 0 && bytes && len == static_cast<size_t>(w) * h * 4) {
        int score = std::abs(w - 24);
        if (score < bestScore) {
          bestScore = score;
          out.w = w;
          out.h = h;
          out.argb.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
          auto *src = static_cast<const uint8_t *>(bytes);
          for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
              size_t idx = static_cast<size_t>(y) * w + x;
              size_t off = idx * 4;
              uint32_t a = src[off + 0];
              uint32_t r = src[off + 1];
              uint32_t g = src[off + 2];
              uint32_t b = src[off + 3];
              uint32_t pr = (r * a + 127) / 255;
              uint32_t pg = (g * a + 127) / 255;
              uint32_t pb = (b * a + 127) / 255;
              out.argb[idx] = (a << 24) | (pr << 16) | (pg << 8) | pb;
            }
          }
        }
      }
      sd_bus_message_exit_container(msg);
    }
    sd_bus_message_exit_container(msg);
  }
  sd_bus_message_unref(msg);
  return out;
}

uint64_t hashRawPixmap(const RawPixmap &raw) {
  uint64_t h = 14695981039346656037ull;
  auto mix = [&](uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  mix(static_cast<uint64_t>(raw.w));
  mix(static_cast<uint64_t>(raw.h));
  for (uint32_t px : raw.argb)
    mix(static_cast<uint64_t>(px));
  return h;
}

ltk::Image rawPixmapToImage(const RawPixmap &raw) {
  if (raw.w <= 0 || raw.h <= 0 ||
      raw.argb.size() != static_cast<size_t>(raw.w) * raw.h) {
    return {};
  }
  return ltk::Image::fromArgb32Premul(
      reinterpret_cast<const uint8_t *>(raw.argb.data()), raw.w, raw.h,
      raw.w * 4);
}

std::string getStrProp(sd_bus *bus, const char *busName, const char *objPath,
                       const char *iface, const char *prop) {
  char *v = nullptr;
  if (sd_bus_get_property_string(bus, busName, objPath, iface, prop, nullptr,
                                 &v) >= 0 &&
      v) {
    std::string s(v);
    free(v);
    return s;
  }
  return "";
}

std::string getObjPathOrStrProp(sd_bus *bus, const char *busName,
                                const char *objPath, const char *iface,
                                const char *prop) {
  sd_bus_message *msg = nullptr;
  if (sd_bus_get_property(bus, busName, objPath, iface, prop, nullptr, &msg,
                          "o") >= 0 &&
      msg) {
    const char *p = nullptr;
    std::string out;
    if (sd_bus_message_read(msg, "o", &p) >= 0 && p)
      out = p;
    sd_bus_message_unref(msg);
    if (!out.empty())
      return out;
  }
  return getStrProp(bus, busName, objPath, iface, prop);
}

std::string normalizeService(const std::string &raw,
                             const std::string &sender) {
  if (raw.empty())
    return "";
  if (raw[0] == '/') {
    if (sender.empty())
      return "";
    return sender + raw;
  }
  if (raw.find('/') != std::string::npos)
    return raw;
  return raw + "/StatusNotifierItem";
}

std::string busNameOfService(const std::string &canonical) {
  size_t slash = canonical.find('/');
  return (slash != std::string::npos) ? canonical.substr(0, slash) : canonical;
}

std::string objectPathOfService(const std::string &canonical) {
  size_t slash = canonical.find('/');
  return (slash != std::string::npos) ? canonical.substr(slash)
                                      : "/StatusNotifierItem";
}

std::vector<std::string> listExistingSniNames(sd_bus *bus) {
  std::vector<std::string> found;
  sd_bus_message *reply = nullptr;
  if (sd_bus_call_method(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                         "org.freedesktop.DBus", "ListNames", nullptr, &reply,
                         "") < 0 ||
      !reply) {
    return found;
  }
  if (sd_bus_message_enter_container(reply, 'a', "s") >= 0) {
    const char *s = nullptr;
    while (sd_bus_message_read(reply, "s", &s) > 0 && s) {
      std::string name(s);
      if (name.rfind("org.kde.StatusNotifierItem-", 0) == 0 ||
          name.rfind("org.freedesktop.StatusNotifierItem-", 0) == 0) {
        found.push_back(name + "/StatusNotifierItem");
      }
    }
    sd_bus_message_exit_container(reply);
  }
  sd_bus_message_unref(reply);
  return found;
}

bool parseMenuNode(sd_bus_message *msg, TrayMenuEntry &out) {
  if (sd_bus_message_enter_container(msg, 'r', "ia{sv}av") <= 0)
    return false;
  sd_bus_message_read(msg, "i", &out.id);
  if (sd_bus_message_enter_container(msg, 'a', "{sv}") >= 0) {
    while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
      const char *k = nullptr;
      sd_bus_message_read(msg, "s", &k);
      if (!k) {
        sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "label") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v) {
          // Strip single underscore mnemonics, preserving __ as literal _
          std::string raw(v);
          std::string clean;
          for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '_' && i + 1 < raw.size()) {
              clean.push_back(raw[i + 1]);
              ++i;
            } else if (raw[i] != '_') {
              clean.push_back(raw[i]);
            }
          }
          out.label = clean;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(k, "icon-name") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v)
          out.iconName = v;
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "type") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v) {
          if (std::strcmp(v, "separator") == 0)
            out.isSeparator = true;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(k, "children-display") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v) {
          if (std::strcmp(v, "submenu") == 0)
            out.hasSubmenu = true;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(k, "toggle-type") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v)
          out.toggleType = v;
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "toggle-state") == 0) {
        int32_t st = -1;
        if (sd_bus_message_read(msg, "v", "i", &st) > 0)
          out.toggleState = st;
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "enabled") == 0) {
        int b = 1;
        if (sd_bus_message_read(msg, "v", "b", &b) > 0)
          out.enabled = (b != 0);
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "visible") == 0) {
        int b = 1;
        if (sd_bus_message_read(msg, "v", "b", &b) > 0)
          out.visible = (b != 0);
        else
          sd_bus_message_skip(msg, "v");
      } else {
        sd_bus_message_skip(msg, "v");
      }
      sd_bus_message_exit_container(msg);
    }
    sd_bus_message_exit_container(msg);
  }
  if (sd_bus_message_enter_container(msg, 'a', "v") >= 0) {
    while (sd_bus_message_enter_container(msg, 'v', "(ia{sv}av)") > 0) {
      TrayMenuEntry child;
      if (parseMenuNode(msg, child) && child.visible) {
        out.children.push_back(std::move(child));
      }
      sd_bus_message_exit_container(msg);
    }
    sd_bus_message_exit_container(msg);
  }
  if (!out.children.empty())
    out.hasSubmenu = true;
  sd_bus_message_exit_container(msg);
  return true;
}

std::vector<TrayMenuEntry> fetchMenuSync(const std::string &busName,
                                         const std::string &menuPath,
                                         int32_t parentId) {
  std::vector<TrayMenuEntry> out;
  if (busName.empty() || menuPath.empty() || menuPath == "/")
    return out;
  sd_bus *bus = nullptr;
  if (sd_bus_open_user(&bus) < 0)
    return out;

  // Notify app before reading layout so Qt/Electron/GTK apps populate menus
  sd_bus_message *atsMsg = nullptr;
  if (sd_bus_message_new_method_call(bus, &atsMsg, busName.c_str(),
                                     menuPath.c_str(), "com.canonical.dbusmenu",
                                     "AboutToShow") >= 0) {
    sd_bus_message_append(atsMsg, "i", parentId);
    sd_bus_message *atsReply = nullptr;
    if (sd_bus_call(bus, atsMsg, 400000, nullptr, &atsReply) >= 0 && atsReply) {
      sd_bus_message_unref(atsReply);
    }
    sd_bus_message_unref(atsMsg);
  }

  sd_bus_message *callMsg = nullptr;
  if (sd_bus_message_new_method_call(bus, &callMsg, busName.c_str(),
                                     menuPath.c_str(), "com.canonical.dbusmenu",
                                     "GetLayout") >= 0) {
    sd_bus_message_append(callMsg, "ii", parentId, -1);
    sd_bus_message_append_strv(callMsg, nullptr);
    sd_bus_message *reply = nullptr;
    if (sd_bus_call(bus, callMsg, 500000, nullptr, &reply) >= 0 && reply) {
      uint32_t rev = 0;
      sd_bus_message_read(reply, "u", &rev);
      TrayMenuEntry root;
      if (parseMenuNode(reply, root)) {
        out = std::move(root.children);
      }
      sd_bus_message_unref(reply);
    }
    sd_bus_message_unref(callMsg);
  }

  sd_bus_unref(bus);
  return out;
}

std::string sanitizeTag(const std::string &raw) {
  std::string out;
  out.reserve(raw.size());
  bool prevUnderscore = true;
  for (unsigned char ch : raw) {
    if (std::isalnum(ch)) {
      out.push_back(static_cast<char>(std::tolower(ch)));
      prevUnderscore = false;
    } else if (!prevUnderscore) {
      out.push_back('_');
      prevUnderscore = true;
    }
  }
  while (!out.empty() && out.back() == '_')
    out.pop_back();
  return out;
}

std::string pathBasename(const std::string &path) {
  size_t slash = path.find_last_of('/');
  return (slash != std::string::npos) ? path.substr(slash + 1) : path;
}

std::string stripExtension(const std::string &name) {
  size_t dot = name.find_last_of('.');
  if (dot != std::string::npos && dot > 0)
    return name.substr(0, dot);
  return name;
}

bool isGenericExecTag(const std::string &t) {
  return t.empty() || t == "browser" || t == "electron" || t == "bwrap" ||
         t == "python" || t == "python3" || t == "node" || t == "java" ||
         t == "bash" || t == "sh" || t == "xdg_dbus_proxy" ||
         t == "chromium_bin";
}

std::string detectVendorFromText(const std::string &raw) {
  std::string low = toLowerCopy(raw);
  if (low.find("yandex") != std::string::npos)
    return "yandex_browser";
  if (low.find("google-chrome") != std::string::npos ||
      low.find("google_chrome") != std::string::npos ||
      low.find("/chrome") != std::string::npos ||
      low.find("chrome") != std::string::npos)
    return "chrome";
  if (low.find("brave") != std::string::npos)
    return "brave";
  if (low.find("vivaldi") != std::string::npos)
    return "vivaldi";
  if (low.find("opera") != std::string::npos)
    return "opera";
  if (low.find("chromium") != std::string::npos)
    return "chromium";
  return "";
}

std::string queryBusProcessTag(sd_bus *bus, const std::string &busName) {
  if (!bus || busName.empty())
    return "";
  uint32_t pid = 0;
  sd_bus_message *reply = nullptr;
  if (sd_bus_call_method(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                         "org.freedesktop.DBus", "GetConnectionUnixProcessID",
                         nullptr, &reply, "s", busName.c_str()) < 0 ||
      !reply) {
    return "";
  }
  sd_bus_message_read(reply, "u", &pid);
  sd_bus_message_unref(reply);
  if (pid == 0)
    return "";

  std::string procBase = "/proc/" + std::to_string(pid);
  char exeBuf[4096];
  ssize_t n = readlink((procBase + "/exe").c_str(), exeBuf, sizeof(exeBuf) - 1);
  if (n > 0) {
    exeBuf[n] = '\0';
    std::string exePath(exeBuf, static_cast<size_t>(n));
    const std::string delSuffix = " (deleted)";
    if (exePath.size() > delSuffix.size() &&
        exePath.compare(exePath.size() - delSuffix.size(), delSuffix.size(),
                        delSuffix) == 0) {
      exePath.erase(exePath.size() - delSuffix.size());
    }
    std::string baseTag = sanitizeTag(pathBasename(exePath));
    if (!isGenericExecTag(baseTag)) {
      if (baseTag == "yandex" &&
          toLowerCopy(exePath).find("browser") != std::string::npos) {
        return "yandex_browser";
      }
      return baseTag;
    }
    // Check parent directories in exe path (e.g. /opt/yandex/browser/browser)
    std::string vendor = detectVendorFromText(exePath);
    if (!vendor.empty())
      return vendor;
    size_t slash = exePath.find_last_of('/');
    while (slash != std::string::npos && slash > 0) {
      size_t prev = exePath.find_last_of('/', slash - 1);
      std::string dir = (prev != std::string::npos)
                            ? exePath.substr(prev + 1, slash - prev - 1)
                            : exePath.substr(0, slash);
      std::string dirTag = sanitizeTag(dir);
      if (!dirTag.empty() && dirTag != "opt" && dirTag != "usr" &&
          dirTag != "bin" && dirTag != "lib" && dirTag != "lib64" &&
          dirTag != "share" && dirTag != "app" && !isGenericExecTag(dirTag)) {
        return dirTag;
      }
      slash = prev;
    }
  }

  // Inspect /proc/<pid>/cmdline for argv[0], .asar path, --class=, --app-id=, vendor tokens
  std::ifstream cmdFile(procBase + "/cmdline", std::ios::binary);
  if (cmdFile.is_open()) {
    std::string raw(4096, '\0');
    cmdFile.read(raw.data(), static_cast<std::streamsize>(raw.size()));
    raw.resize(static_cast<size_t>(cmdFile.gcount()));
    if (!raw.empty()) {
      std::vector<std::string> args;
      size_t pos = 0;
      while (pos < raw.size()) {
        size_t nul = raw.find('\0', pos);
        if (nul == std::string::npos) {
          args.push_back(raw.substr(pos));
          break;
        }
        if (nul > pos)
          args.push_back(raw.substr(pos, nul - pos));
        pos = nul + 1;
      }
      for (const auto &a : args) {
        if (a.rfind("--class=", 0) == 0 && a.size() > 8) {
          std::string t = sanitizeTag(a.substr(8));
          if (!isGenericExecTag(t))
            return t;
        } else if (a.rfind("--app-id=", 0) == 0 && a.size() > 9) {
          std::string t = sanitizeTag(a.substr(9));
          if (!t.empty())
            return t;
        } else if (a.find(".asar") != std::string::npos) {
          std::string t = sanitizeTag(stripExtension(pathBasename(a)));
          if (!isGenericExecTag(t))
            return t;
        }
      }
      for (const auto &a : args) {
        std::string vendor = detectVendorFromText(a);
        if (!vendor.empty())
          return vendor;
      }
      if (!args.empty()) {
        std::string t = sanitizeTag(pathBasename(args[0]));
        if (!isGenericExecTag(t))
          return t;
      }
    }
  }

  // Fallback to /proc/<pid>/comm
  std::ifstream commFile(procBase + "/comm");
  if (commFile.is_open()) {
    std::string comm;
    std::getline(commFile, comm);
    std::string t = sanitizeTag(comm);
    if (!isGenericExecTag(t))
      return t;
  }
  return "";
}

bool isGenericSniId(const std::string &id) {
  return id.rfind("chrome_status_icon", 0) == 0 || id == "appindicator" ||
         id == "StatusNotifierItem";
}

std::string fallbackDiscriminator(const TrayItemInfo &item,
                                  const std::string &procTag) {
  std::string t = sanitizeTag(procTag);
  if (!t.empty())
    return t;
  if (!item.iconName.empty()) {
    std::string iconBase = pathBasename(item.iconName);
    t = sanitizeTag(stripExtension(iconBase));
    if (!t.empty())
      return t;
  }
  if (!item.tooltipTitle.empty()) {
    t = sanitizeTag(item.tooltipTitle);
    if (!t.empty())
      return t;
  }
  if (!item.title.empty()) {
    t = sanitizeTag(item.title);
    if (!t.empty())
      return t;
  }
  return "";
}

void sortByOrder(std::vector<const TrayItemInfo *> &list,
                 const std::vector<std::string> &order) {
  if (order.empty() || list.size() <= 1)
    return;
  std::unordered_map<std::string, size_t> pos;
  pos.reserve(order.size());
  for (size_t i = 0; i < order.size(); ++i) {
    if (pos.find(order[i]) == pos.end())
      pos[order[i]] = i;
  }
  std::stable_sort(list.begin(), list.end(),
                   [&](const TrayItemInfo *a, const TrayItemInfo *b) {
                     auto ia = pos.find(a->id);
                     auto ib = pos.find(b->id);
                     size_t pa = (ia != pos.end()) ? ia->second : SIZE_MAX;
                     size_t pb = (ib != pos.end()) ? ib->second : SIZE_MAX;
                     return pa < pb;
                   });
}

} // namespace

struct SysTrayBusCallbacks {
  static int registerItem(sd_bus_message *m, void *userdata, sd_bus_error *) {
    auto *self = static_cast<SysTrayService *>(userdata);
    const char *svc = nullptr;
    int r = sd_bus_message_read(m, "s", &svc);
    if (r < 0)
      return r;
    const char *sender = sd_bus_message_get_sender(m);
    self->handleRegisterItem(svc ? svc : "", sender ? sender : "");
    return sd_bus_reply_method_return(m, "");
  }

  static int registerHost(sd_bus_message *m, void *userdata, sd_bus_error *) {
    auto *self = static_cast<SysTrayService *>(userdata);
    const char *host = nullptr;
    int r = sd_bus_message_read(m, "s", &host);
    if (r < 0)
      return r;
    self->handleRegisterHost(host ? host : "");
    return sd_bus_reply_method_return(m, "");
  }

  static int getRegisteredItems(sd_bus *, const char *, const char *,
                                const char *, sd_bus_message *reply,
                                void *userdata, sd_bus_error *) {
    auto *self = static_cast<SysTrayService *>(userdata);
    int r = sd_bus_message_open_container(reply, 'a', "s");
    if (r < 0)
      return r;
    for (const auto &it : self->watchedItems_) {
      r = sd_bus_message_append(reply, "s", it.service.c_str());
      if (r < 0)
        return r;
    }
    return sd_bus_message_close_container(reply);
  }

  static int getIsHostRegistered(sd_bus *, const char *, const char *,
                                 const char *, sd_bus_message *reply, void *,
                                 sd_bus_error *) {
    return sd_bus_message_append(reply, "b", 1);
  }

  static int getProtocolVersion(sd_bus *, const char *, const char *,
                                const char *, sd_bus_message *reply, void *,
                                sd_bus_error *) {
    return sd_bus_message_append(reply, "i", 0);
  }

  static int onNameOwnerChanged(sd_bus_message *m, void *userdata,
                                sd_bus_error *) {
    auto *self = static_cast<SysTrayService *>(userdata);
    const char *name = nullptr;
    const char *oldOwner = nullptr;
    const char *newOwner = nullptr;
    if (sd_bus_message_read(m, "sss", &name, &oldOwner, &newOwner) >= 0 &&
        name) {
      self->handleNameOwnerChanged(name, oldOwner ? oldOwner : "",
                                   newOwner ? newOwner : "");
    }
    return 0;
  }

  static int onWatcherSignal(sd_bus_message *, void *userdata, sd_bus_error *) {
    auto *self = static_cast<SysTrayService *>(userdata);
    self->scheduleRefresh(true, 60);
    return 0;
  }

  static int onItemUpdated(sd_bus_message *, void *userdata, sd_bus_error *) {
    auto *self = static_cast<SysTrayService *>(userdata);
    self->scheduleRefresh(true, 80);
    return 0;
  }
};

// Keep static storage so union padding in sd_bus_vtable is zero-initialized.
static const sd_bus_vtable kWatcherVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("RegisterStatusNotifierItem", "s", "",
                  SysTrayBusCallbacks::registerItem,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("RegisterStatusNotifierHost", "s", "",
                  SysTrayBusCallbacks::registerHost,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("RegisteredStatusNotifierItems", "as",
                    SysTrayBusCallbacks::getRegisteredItems, 0,
                    SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("IsStatusNotifierHostRegistered", "b",
                    SysTrayBusCallbacks::getIsHostRegistered, 0,
                    SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("ProtocolVersion", "i",
                    SysTrayBusCallbacks::getProtocolVersion, 0,
                    SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_SIGNAL("StatusNotifierItemRegistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierItemUnregistered", "s", 0),
    SD_BUS_SIGNAL("StatusNotifierHostRegistered", "", 0),
    SD_BUS_SIGNAL("StatusNotifierHostUnregistered", "", 0),
    SD_BUS_VTABLE_END,
};

SysTrayService::SysTrayService(ProcessRunner &runner) : runner_(runner) {}
SysTrayService::~SysTrayService() {
  *alive_ = false;
  teardownBus();
  clearPixmaps();
}

void SysTrayService::teardownBus() {
  for (auto *slot : matchSlots_) {
    if (slot)
      sd_bus_slot_unref(slot);
  }
  matchSlots_.clear();
  if (vtableSlot_) {
    sd_bus_slot_unref(vtableSlot_);
    vtableSlot_ = nullptr;
  }
  if (bus_) {
    sd_bus_flush_close_unref(bus_);
    bus_ = nullptr;
  }
  hostingWatcher_ = false;
}

void SysTrayService::clearPixmaps() {
  for (auto &it : items_) {
    it.pixmap = {};
    it.pixmapHash = 0;
  }
}

int SysTrayService::busFd() const {
  return bus_ ? sd_bus_get_fd(bus_) : -1;
}

void SysTrayService::processBusEvents() {
  if (!bus_)
    return;
  while (true) {
    int r = sd_bus_process(bus_, nullptr);
    if (r < 0) {
      if (r == -EAGAIN || r == -EINTR)
        break;
      teardownBus();
      break;
    }
    if (r == 0)
      break;
  }
}

const TrayItemInfo *
SysTrayService::findByService(const std::string &service) const {
  for (const auto &it : items_) {
    if (it.service == service)
      return &it;
  }
  return nullptr;
}

void SysTrayService::emitWatcherSignal(const char *member, const char *arg) {
  if (!bus_ || !hostingWatcher_)
    return;
  if (arg) {
    sd_bus_emit_signal(bus_, "/StatusNotifierWatcher",
                       "org.kde.StatusNotifierWatcher", member, "s", arg);
  } else {
    sd_bus_emit_signal(bus_, "/StatusNotifierWatcher",
                       "org.kde.StatusNotifierWatcher", member, "");
  }
  sd_bus_flush(bus_);
}

void SysTrayService::handleRegisterItem(const std::string &rawService,
                                        const std::string &sender) {
  std::string canonical = normalizeService(rawService, sender);
  if (canonical.empty())
    return;
  std::string bname = busNameOfService(canonical);
  bool exists = false;
  for (auto &w : watchedItems_) {
    if (w.service == canonical) {
      if (!sender.empty())
        w.owner = sender;
      exists = true;
      break;
    }
  }
  if (!exists) {
    watchedItems_.push_back({canonical, bname, sender});
    emitWatcherSignal("StatusNotifierItemRegistered", canonical.c_str());
    if (std::getenv("LBAR_DEBUG") != nullptr) {
      std::cerr << "[LBAR_DEBUG] SNI registered: " << canonical << "\n";
    }
  }
  scheduleRefresh(true, 60);
}

void SysTrayService::handleRegisterHost(const std::string &hostName) {
  if (hostName.empty())
    return;
  if (std::find(watchedHosts_.begin(), watchedHosts_.end(), hostName) ==
      watchedHosts_.end()) {
    watchedHosts_.push_back(hostName);
    emitWatcherSignal("StatusNotifierHostRegistered", nullptr);
  }
}

void SysTrayService::handleNameOwnerChanged(const std::string &name,
                                            const std::string &,
                                            const std::string &newOwner) {
  if (!newOwner.empty())
    return;

  if (!hostingWatcher_ && name == "org.kde.StatusNotifierWatcher") {
    tryClaimWatcher();
    return;
  }

  if (hostingWatcher_) {
    bool removedAny = false;
    for (auto it = watchedItems_.begin(); it != watchedItems_.end();) {
      if (it->busName == name || it->owner == name) {
        std::string gone = it->service;
        it = watchedItems_.erase(it);
        emitWatcherSignal("StatusNotifierItemUnregistered", gone.c_str());
        removedAny = true;
      } else {
        ++it;
      }
    }
    auto hit = std::find(watchedHosts_.begin(), watchedHosts_.end(), name);
    if (hit != watchedHosts_.end()) {
      watchedHosts_.erase(hit);
      emitWatcherSignal("StatusNotifierHostUnregistered", nullptr);
    }
    if (removedAny)
      scheduleRefresh(true, 40);
  }
}

void SysTrayService::scheduleRefresh(bool force, uint64_t delayMs) {
  debouncedRefreshPending_ = true;
  debouncedRefreshForce_ |= force;
  uint64_t target = steadyNowMs() + delayMs;
  if (debouncedRefreshAtMs_ == 0 || target < debouncedRefreshAtMs_) {
    debouncedRefreshAtMs_ = target;
  }
}

void SysTrayService::setupBusMatches() {
  if (!bus_)
    return;
  auto addMatch = [&](const char *rule, sd_bus_message_handler_t cb) {
    sd_bus_slot *slot = nullptr;
    if (sd_bus_add_match(bus_, &slot, rule, cb, this) >= 0 && slot) {
      matchSlots_.push_back(slot);
    }
  };
  addMatch("type='signal',sender='org.freedesktop.DBus',"
           "interface='org.freedesktop.DBus',member='NameOwnerChanged'",
           SysTrayBusCallbacks::onNameOwnerChanged);
  addMatch("type='signal',interface='org.kde.StatusNotifierWatcher',"
           "member='StatusNotifierItemRegistered'",
           SysTrayBusCallbacks::onWatcherSignal);
  addMatch("type='signal',interface='org.kde.StatusNotifierWatcher',"
           "member='StatusNotifierItemUnregistered'",
           SysTrayBusCallbacks::onWatcherSignal);
  for (const char *iface :
       {"org.kde.StatusNotifierItem", "org.freedesktop.StatusNotifierItem"}) {
    for (const char *member : {"NewIcon", "NewAttentionIcon", "NewStatus",
                               "NewTitle", "NewToolTip"}) {
      std::string rule = std::string("type='signal',interface='") + iface +
                         "',member='" + member + "'";
      addMatch(rule.c_str(), SysTrayBusCallbacks::onItemUpdated);
    }
  }
}

void SysTrayService::registerHostOnExternalWatcher() {
  std::string host = hostBusName_;
  if (host.empty())
    return;
  runner_.runJob(
      [host]() {
        sd_bus *b = nullptr;
        if (sd_bus_open_user(&b) < 0)
          return;
        sd_bus_set_method_call_timeout(b, kBusCallTimeoutUsec);
        sd_bus_call_method(b, "org.kde.StatusNotifierWatcher",
                           "/StatusNotifierWatcher",
                           "org.kde.StatusNotifierWatcher",
                           "RegisterStatusNotifierHost", nullptr, nullptr, "s",
                           host.c_str());
        sd_bus_flush_close_unref(b);
      },
      nullptr);
}

void SysTrayService::tryClaimWatcher() {
  if (!bus_)
    return;
  int r = sd_bus_request_name(bus_, "org.kde.StatusNotifierWatcher", 0);
  if (r >= 0) {
    hostingWatcher_ = true;
    needsSeedScan_ = true;
    if (std::find(watchedHosts_.begin(), watchedHosts_.end(), hostBusName_) ==
        watchedHosts_.end()) {
      watchedHosts_.push_back(hostBusName_);
    }
    emitWatcherSignal("StatusNotifierHostRegistered", nullptr);
    if (std::getenv("LBAR_DEBUG") != nullptr) {
      std::cerr << "[LBAR_DEBUG] SysTray hosting org.kde.StatusNotifierWatcher\n";
    }
    scheduleRefresh(true, 10);
  } else {
    hostingWatcher_ = false;
    needsSeedScan_ = false;
    registerHostOnExternalWatcher();
    if (std::getenv("LBAR_DEBUG") != nullptr) {
      std::cerr << "[LBAR_DEBUG] SysTray using external StatusNotifierWatcher\n";
    }
  }
}

void SysTrayService::init() {
  hostBusName_ = "org.kde.StatusNotifierHost-" + std::to_string(getpid());
  if (sd_bus_open_user(&bus_) >= 0 && bus_) {
    sd_bus_set_method_call_timeout(bus_, kBusCallTimeoutUsec);
    sd_bus_add_object_vtable(bus_, &vtableSlot_, "/StatusNotifierWatcher",
                             "org.kde.StatusNotifierWatcher", kWatcherVtable,
                             this);
    sd_bus_request_name(bus_, hostBusName_.c_str(), 0);
    setupBusMatches();
    tryClaimWatcher();
    sd_bus_flush(bus_);
  }
  refresh(true);
  nextPollMs_ = steadyNowMs() + 4000;
}

void SysTrayService::refresh(bool force) {
  if (inFlight_) {
    refreshPending_ = true;
    forceRefresh_ |= force;
    return;
  }
  inFlight_ = true;
  auto alive = alive_;
  bool hosting = hostingWatcher_;
  bool seedScan = needsSeedScan_;
  needsSeedScan_ = false;
  auto localWatched = watchedItems_;
  auto prevServices = lastServices_;
  auto unchanged = std::make_shared<bool>(false);
  auto newServices = std::make_shared<std::vector<std::string>>();
  auto seededItems = std::make_shared<std::vector<WatchedItem>>();
  auto fetched = std::make_shared<std::vector<RawTrayItem>>();

  runner_.runJob(
      [hosting, seedScan, force, localWatched, prevServices, unchanged,
       newServices, seededItems, fetched]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, kBusCallTimeoutUsec);

        std::vector<std::string> entries;
        if (hosting) {
          for (const auto &w : localWatched) {
            if (std::find(entries.begin(), entries.end(), w.service) ==
                entries.end()) {
              entries.push_back(w.service);
            }
          }
          if (seedScan) {
            for (const auto &cand : listExistingSniNames(bus)) {
              if (std::find(entries.begin(), entries.end(), cand) ==
                  entries.end()) {
                entries.push_back(cand);
                std::string bname = busNameOfService(cand);
                std::string ownerStr;
                sd_bus_message *ownerReply = nullptr;
                if (sd_bus_call_method(bus, "org.freedesktop.DBus",
                                       "/org/freedesktop/DBus",
                                       "org.freedesktop.DBus", "GetNameOwner",
                                       nullptr, &ownerReply, "s",
                                       bname.c_str()) >= 0 &&
                    ownerReply) {
                  const char *owner = nullptr;
                  if (sd_bus_message_read(ownerReply, "s", &owner) >= 0 &&
                      owner) {
                    ownerStr = owner;
                  }
                  sd_bus_message_unref(ownerReply);
                }
                seededItems->push_back({cand, bname, ownerStr});
              }
            }
          }
        } else {
          sd_bus_message *msg = nullptr;
          if (sd_bus_get_property(bus, "org.kde.StatusNotifierWatcher",
                                  "/StatusNotifierWatcher",
                                  "org.kde.StatusNotifierWatcher",
                                  "RegisteredStatusNotifierItems", nullptr,
                                  &msg, "as") < 0) {
            sd_bus_flush_close_unref(bus);
            return;
          }
          if (sd_bus_message_enter_container(msg, 'a', "s") >= 0) {
            const char *s = nullptr;
            while (sd_bus_message_read(msg, "s", &s) > 0 && s) {
              std::string norm = normalizeService(s, "");
              if (!norm.empty() &&
                  std::find(entries.begin(), entries.end(), norm) ==
                      entries.end()) {
                entries.push_back(std::move(norm));
              }
            }
            sd_bus_message_exit_container(msg);
          }
          sd_bus_message_unref(msg);
        }

        if (!force && entries == prevServices) {
          *unchanged = true;
          sd_bus_flush_close_unref(bus);
          return;
        }

        *newServices = entries;
        std::vector<std::string> procTags;
        procTags.reserve(entries.size());
        for (const auto &raw : entries) {
          RawTrayItem ri;
          auto &item = ri.info;
          item.service = raw;
          item.busName = busNameOfService(raw);
          item.objectPath = objectPathOfService(raw);

          const char *iface = "org.kde.StatusNotifierItem";
          item.id = getStrProp(bus, item.busName.c_str(),
                               item.objectPath.c_str(), iface, "Id");
          item.title = getStrProp(bus, item.busName.c_str(),
                                  item.objectPath.c_str(), iface, "Title");
          std::string st = getStrProp(bus, item.busName.c_str(),
                                      item.objectPath.c_str(), iface, "Status");
          item.iconName = getStrProp(bus, item.busName.c_str(),
                                     item.objectPath.c_str(), iface,
                                     "IconName");
          if (item.id.empty() && item.title.empty() && st.empty() &&
              item.iconName.empty()) {
            const char *fdIface = "org.freedesktop.StatusNotifierItem";
            std::string fdId = getStrProp(bus, item.busName.c_str(),
                                          item.objectPath.c_str(), fdIface, "Id");
            std::string fdTitle =
                getStrProp(bus, item.busName.c_str(), item.objectPath.c_str(),
                           fdIface, "Title");
            std::string fdSt =
                getStrProp(bus, item.busName.c_str(), item.objectPath.c_str(),
                           fdIface, "Status");
            std::string fdIcon =
                getStrProp(bus, item.busName.c_str(), item.objectPath.c_str(),
                           fdIface, "IconName");
            if (!fdId.empty() || !fdTitle.empty() || !fdSt.empty() ||
                !fdIcon.empty()) {
              iface = fdIface;
              item.id = std::move(fdId);
              item.title = std::move(fdTitle);
              st = std::move(fdSt);
              item.iconName = std::move(fdIcon);
            }
          }
          item.interfaceName = iface;
          if (!st.empty())
            item.status = st;
          item.iconThemePath =
              getStrProp(bus, item.busName.c_str(), item.objectPath.c_str(),
                         iface, "IconThemePath");
          item.menuPath = getObjPathOrStrProp(bus, item.busName.c_str(),
                                              item.objectPath.c_str(), iface,
                                              "Menu");
          item.hasMenu = !item.menuPath.empty() && item.menuPath != "/";

          int isMenu = 0;
          if (sd_bus_get_property_trivial(bus, item.busName.c_str(),
                                          item.objectPath.c_str(), iface,
                                          "ItemIsMenu", nullptr, 'b',
                                          &isMenu) >= 0) {
            item.itemIsMenu = (isMenu != 0);
          }

          if (item.id.empty())
            item.id = item.busName;

          if (item.status == "NeedsAttention") {
            std::string attName =
                getStrProp(bus, item.busName.c_str(), item.objectPath.c_str(),
                           iface, "AttentionIconName");
            if (!attName.empty())
              item.iconName = std::move(attName);
            ri.pixmap = readBestIconPixmapRaw(bus, item.busName.c_str(),
                                              item.objectPath.c_str(), iface,
                                              "AttentionIconPixmap");
          }
          if (ri.pixmap.argb.empty()) {
            ri.pixmap = readBestIconPixmapRaw(bus, item.busName.c_str(),
                                              item.objectPath.c_str(), iface,
                                              "IconPixmap");
          }

          sd_bus_message *tt = nullptr;
          if (sd_bus_get_property(bus, item.busName.c_str(),
                                  item.objectPath.c_str(), iface, "ToolTip",
                                  nullptr, &tt, "(sa(iiay)ss)") >= 0) {
            if (sd_bus_message_enter_container(tt, 'r', "sa(iiay)ss") >= 0) {
              const char *icon = nullptr;
              const char *tTitle = nullptr;
              const char *tDesc = nullptr;
              sd_bus_message_read(tt, "s", &icon);
              sd_bus_message_skip(tt, "a(iiay)");
              sd_bus_message_read(tt, "ss", &tTitle, &tDesc);
              if (tTitle)
                item.tooltipTitle = tTitle;
              if (tDesc)
                item.tooltipDesc = tDesc;
              sd_bus_message_exit_container(tt);
            }
            sd_bus_message_unref(tt);
          }

          procTags.push_back(queryBusProcessTag(bus, item.busName));
          fetched->push_back(std::move(ri));
        }
        if (!fetched->empty()) {
          std::vector<TrayItemInfo> tmpItems;
          tmpItems.reserve(fetched->size());
          for (const auto &ri : *fetched)
            tmpItems.push_back(ri.info);
          SysTrayService::disambiguateItemIds(tmpItems, procTags);
          for (size_t i = 0; i < fetched->size(); ++i)
            (*fetched)[i].info.id = std::move(tmpItems[i].id);
        }
        sd_bus_flush_close_unref(bus);
      },
      [this, alive, unchanged, newServices, seededItems, fetched]() {
        if (!*alive)
          return;
        inFlight_ = false;
        if (hostingWatcher_ && !seededItems->empty()) {
          for (const auto &s : *seededItems) {
            bool found = false;
            for (const auto &w : watchedItems_) {
              if (w.service == s.service) {
                found = true;
                break;
              }
            }
            if (!found) {
              watchedItems_.push_back(s);
              emitWatcherSignal("StatusNotifierItemRegistered",
                                s.service.c_str());
            }
          }
        }
        if (!*unchanged) {
          lastServices_ = std::move(*newServices);
          std::vector<TrayItemInfo> nextItems;
          nextItems.reserve(fetched->size());
          for (auto &ri : *fetched) {
            ltk::Image newImg;
            uint64_t gen = 0;
            uint64_t hash = 0;
            bool reused = false;
            if (ri.pixmap.w > 0 && ri.pixmap.h > 0 &&
                ri.pixmap.argb.size() ==
                    static_cast<size_t>(ri.pixmap.w) * ri.pixmap.h) {
              hash = hashRawPixmap(ri.pixmap);
              for (auto &old : items_) {
                if (old.pixmap.valid() && old.service == ri.info.service &&
                    old.objectPath == ri.info.objectPath &&
                    old.id == ri.info.id) {
                  if (old.pixmapHash == hash &&
                      old.pixmap.width() == ri.pixmap.w &&
                      old.pixmap.height() == ri.pixmap.h) {
                    newImg = std::move(old.pixmap);
                    gen = old.pixmapGen;
                    reused = true;
                  }
                  break;
                }
              }
              if (!reused) {
                newImg = rawPixmapToImage(ri.pixmap);
                if (newImg.valid())
                  gen = nextPixmapGen_++;
              }
            }
            ri.info.pixmap = std::move(newImg);
            ri.info.pixmapGen = gen;
            ri.info.pixmapHash = hash;
            nextItems.push_back(std::move(ri.info));
          }
          bool changed = (nextItems.size() != items_.size());
          if (!changed) {
            for (size_t i = 0; i < nextItems.size(); ++i) {
              const auto &a = items_[i];
              const auto &b = nextItems[i];
              if (a.service != b.service || a.busName != b.busName ||
                  a.objectPath != b.objectPath ||
                  a.interfaceName != b.interfaceName || a.id != b.id ||
                  a.title != b.title || a.iconName != b.iconName ||
                  a.iconThemePath != b.iconThemePath || a.status != b.status ||
                  a.tooltipTitle != b.tooltipTitle ||
                  a.tooltipDesc != b.tooltipDesc || a.menuPath != b.menuPath ||
                  a.hasMenu != b.hasMenu || a.itemIsMenu != b.itemIsMenu ||
                  a.pixmapGen != b.pixmapGen) {
                changed = true;
                break;
              }
            }
          }
          clearPixmaps();
          items_ = std::move(nextItems);
          if (changed && onChanged)
            onChanged();
        }
        if (refreshPending_) {
          bool nextForce = forceRefresh_;
          refreshPending_ = false;
          forceRefresh_ = false;
          refresh(nextForce);
        }
      });
}

std::vector<const TrayItemInfo *>
SysTrayService::pinnedItems(const std::vector<std::string> &userList,
                            bool invertPins, bool filterPassive,
                            const std::vector<std::string> &order) const {
  std::vector<const TrayItemInfo *> out;
  for (const auto &it : items_) {
    if (filterPassive && it.status == "Passive")
      continue;
    bool inList =
        std::find(userList.begin(), userList.end(), it.id) != userList.end();
    if (invertPins ? !inList : inList)
      out.push_back(&it);
  }
  sortByOrder(out, order);
  return out;
}

std::vector<const TrayItemInfo *>
SysTrayService::unpinnedItems(const std::vector<std::string> &userList,
                              bool invertPins, bool filterPassive,
                              const std::vector<std::string> &order) const {
  std::vector<const TrayItemInfo *> out;
  for (const auto &it : items_) {
    if (filterPassive && it.status == "Passive")
      continue;
    bool inList =
        std::find(userList.begin(), userList.end(), it.id) != userList.end();
    if (invertPins ? inList : !inList)
      out.push_back(&it);
  }
  sortByOrder(out, order);
  return out;
}

std::string SysTrayService::tooltipFor(const TrayItemInfo &item,
                                       bool showItemId) {
  std::string r = !item.tooltipTitle.empty()
                      ? item.tooltipTitle
                      : (!item.title.empty() ? item.title : item.id);
  if (!item.tooltipDesc.empty())
    r += " • " + item.tooltipDesc;
  if (showItemId && !item.id.empty())
    r += "\n[" + item.id + "]";
  return r;
}

void SysTrayService::disambiguateItemIds(
    std::vector<TrayItemInfo> &items,
    const std::vector<std::string> &procTags) {
  // Pass 1: persistently tag generic SNI IDs (e.g. Chromium browsers all share chrome_status_icon_1)
  for (size_t i = 0; i < items.size(); ++i) {
    if (isGenericSniId(items[i].id)) {
      std::string ptag = (i < procTags.size()) ? procTags[i] : "";
      std::string disc = fallbackDiscriminator(items[i], ptag);
      if (!disc.empty())
        items[i].id += ":" + disc;
    }
  }

  // Pass 2: if any IDs still collide, try appending fallback discriminator
  std::unordered_map<std::string, int> counts;
  for (const auto &it : items)
    counts[it.id]++;
  for (size_t i = 0; i < items.size(); ++i) {
    if (counts[items[i].id] > 1 && items[i].id.find(':') == std::string::npos) {
      std::string ptag = (i < procTags.size()) ? procTags[i] : "";
      std::string disc = fallbackDiscriminator(items[i], ptag);
      if (!disc.empty())
        items[i].id += ":" + disc;
    }
  }

  // Pass 3: deterministic #2, #3... suffix for any remaining exact duplicates
  counts.clear();
  for (const auto &it : items)
    counts[it.id]++;
  std::unordered_set<std::string> used;
  for (auto &it : items) {
    if (counts[it.id] > 1 && used.count(it.id) > 0) {
      std::string base = it.id;
      int n = 2;
      std::string cand;
      do {
        cand = base + "#" + std::to_string(n++);
      } while (used.count(cand) > 0 || counts.count(cand) > 0);
      it.id = std::move(cand);
    }
    used.insert(it.id);
  }
}

void SysTrayService::activateItem(const TrayItemInfo &item, int x, int y) {
  if (item.busName.empty())
    return;
  std::string busName = item.busName;
  std::string objPath = item.objectPath;
  std::string iface = item.interfaceName.empty() ? "org.kde.StatusNotifierItem"
                                                 : item.interfaceName;
  runner_.runJob(
      [busName, objPath, iface, x, y]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, kBusCallTimeoutUsec);
        sd_bus_call_method(bus, busName.c_str(), objPath.c_str(), iface.c_str(),
                           "Activate", nullptr, nullptr, "ii", x, y);
        sd_bus_flush_close_unref(bus);
      },
      nullptr);
}

void SysTrayService::secondaryActivateItem(const TrayItemInfo &item, int x,
                                           int y) {
  if (item.busName.empty())
    return;
  std::string busName = item.busName;
  std::string objPath = item.objectPath;
  std::string iface = item.interfaceName.empty() ? "org.kde.StatusNotifierItem"
                                                 : item.interfaceName;
  runner_.runJob(
      [busName, objPath, iface, x, y]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, kBusCallTimeoutUsec);
        sd_bus_call_method(bus, busName.c_str(), objPath.c_str(), iface.c_str(),
                           "SecondaryActivate", nullptr, nullptr, "ii", x, y);
        sd_bus_flush_close_unref(bus);
      },
      nullptr);
}

std::vector<TrayMenuEntry> SysTrayService::fetchMenu(const TrayItemInfo &item,
                                                     int32_t parentId) {
  if (!item.hasMenu || item.busName.empty())
    return {};
  return fetchMenuSync(item.busName, item.menuPath, parentId);
}

void SysTrayService::fetchMenuAsync(
    const TrayItemInfo &item,
    std::function<void(std::vector<TrayMenuEntry>)> cb) {
  fetchSubMenuAsync(item, 0, std::move(cb));
}

void SysTrayService::fetchSubMenuAsync(
    const TrayItemInfo &item, int32_t parentId,
    std::function<void(std::vector<TrayMenuEntry>)> cb) {
  if (!cb)
    return;
  if (!item.hasMenu || item.busName.empty()) {
    cb({});
    return;
  }
  auto alive = alive_;
  auto result = std::make_shared<std::vector<TrayMenuEntry>>();
  std::string busName = item.busName;
  std::string menuPath = item.menuPath;
  runner_.runJob(
      [busName, menuPath, parentId, result]() {
        *result = fetchMenuSync(busName, menuPath, parentId);
      },
      [alive, result, cb = std::move(cb)]() mutable {
        if (!*alive)
          return;
        cb(std::move(*result));
      });
}

void SysTrayService::triggerMenuEntry(const TrayItemInfo &item,
                                      int32_t entryId) {
  if (!item.hasMenu || item.busName.empty())
    return;
  std::string busName = item.busName;
  std::string menuPath = item.menuPath;
  runner_.runJob(
      [busName, menuPath, entryId]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0)
          return;
        sd_bus_set_method_call_timeout(bus, kBusCallTimeoutUsec);
        sd_bus_call_method(bus, busName.c_str(), menuPath.c_str(),
                           "com.canonical.dbusmenu", "Event", nullptr, nullptr,
                           "isvu", entryId, "clicked", "i", 0,
                           static_cast<uint32_t>(0));
        sd_bus_flush_close_unref(bus);
      },
      nullptr);
}

void SysTrayService::setSnapshotItems(std::vector<TrayItemInfo> items) {
  clearPixmaps();
  items_ = std::move(items);
  lastServices_.clear();
  for (auto &it : items_) {
    if (it.service.empty())
      it.service = it.id;
    if (it.pixmap.valid() && it.pixmapGen == 0)
      it.pixmapGen = nextPixmapGen_++;
    lastServices_.push_back(it.service);
  }
}

void SysTrayService::tick(uint64_t nowMs) {
  if (debouncedRefreshPending_ && nowMs >= debouncedRefreshAtMs_) {
    bool force = debouncedRefreshForce_;
    debouncedRefreshPending_ = false;
    debouncedRefreshForce_ = false;
    debouncedRefreshAtMs_ = 0;
    refresh(force);
  }
  if (nowMs >= nextPollMs_) {
    nextPollMs_ = nowMs + (bus_ ? 10000 : 4000);
    refresh(bus_ == nullptr);
  }
}

uint64_t SysTrayService::nextWakeupMs(uint64_t nowMs) const {
  uint64_t next = (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
  if (debouncedRefreshPending_) {
    uint64_t rem =
        (debouncedRefreshAtMs_ <= nowMs) ? 0 : (debouncedRefreshAtMs_ - nowMs);
    next = std::min(next, rem);
  }
  return next;
}

} // namespace lbar
