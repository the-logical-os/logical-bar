#include "services/MprisService.hpp"
#include "core/Types.hpp"

#include <systemd/sd-bus.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <vector>

namespace lbar {

namespace {

std::mutex gMprisBusMutex;
sd_bus *gMprisUserBus = nullptr;

sd_bus *acquireMprisUserBus() {
  if (!gMprisUserBus) {
    if (sd_bus_open_user(&gMprisUserBus) < 0 || !gMprisUserBus) {
      gMprisUserBus = nullptr;
      return nullptr;
    }
    // Short 250ms per-call timeout keeps stuck players from stalling updates.
    sd_bus_set_method_call_timeout(gMprisUserBus, 250000ULL);
  }
  return gMprisUserBus;
}

void resetMprisUserBus() {
  if (gMprisUserBus) {
    sd_bus_unref(gMprisUserBus);
    gMprisUserBus = nullptr;
  }
}

void parseMetadataDict(sd_bus_message *msg, MprisState &cur) {
  if (sd_bus_message_enter_container(msg, 'a', "{sv}") < 0)
    return;
  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *k = nullptr;
    if (sd_bus_message_read(msg, "s", &k) > 0 && k) {
      if (std::strcmp(k, "xesam:title") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v)
          cur.trackTitle = v;
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "xesam:album") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v)
          cur.trackAlbum = v;
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "mpris:artUrl") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v)
          cur.artUrl = v;
        else
          sd_bus_message_skip(msg, "v");
      } else if (std::strcmp(k, "mpris:trackid") == 0) {
        const char *vContents = nullptr;
        if (sd_bus_message_peek_type(msg, nullptr, &vContents) >= 0 &&
            vContents &&
            (std::strcmp(vContents, "o") == 0 ||
             std::strcmp(vContents, "s") == 0)) {
          if (sd_bus_message_enter_container(msg, 'v', vContents) >= 0) {
            const char *v = nullptr;
            if (sd_bus_message_read_basic(msg, vContents[0], &v) >= 0 && v)
              cur.trackId = v;
            sd_bus_message_exit_container(msg);
          }
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(k, "xesam:artist") == 0) {
        if (sd_bus_message_enter_container(msg, 'v', "as") >= 0) {
          if (sd_bus_message_enter_container(msg, 'a', "s") >= 0) {
            const char *a = nullptr;
            if (sd_bus_message_read(msg, "s", &a) > 0 && a)
              cur.trackArtist = a;
            while (sd_bus_message_read(msg, "s", &a) > 0) {
            }
            sd_bus_message_exit_container(msg);
          }
          sd_bus_message_exit_container(msg);
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(k, "mpris:length") == 0) {
        const char *vContents = nullptr;
        if (sd_bus_message_peek_type(msg, nullptr, &vContents) >= 0 &&
            vContents &&
            (std::strcmp(vContents, "x") == 0 ||
             std::strcmp(vContents, "t") == 0 ||
             std::strcmp(vContents, "d") == 0)) {
          if (sd_bus_message_enter_container(msg, 'v', vContents) >= 0) {
            if (vContents[0] == 'x') {
              int64_t lenUsec = 0;
              if (sd_bus_message_read_basic(msg, 'x', &lenUsec) >= 0)
                cur.lengthSec = std::max(0.0, static_cast<double>(lenUsec) / 1e6);
            } else if (vContents[0] == 't') {
              uint64_t ulen = 0;
              if (sd_bus_message_read_basic(msg, 't', &ulen) >= 0)
                cur.lengthSec = std::max(0.0, static_cast<double>(ulen) / 1e6);
            } else if (vContents[0] == 'd') {
              double dlen = 0.0;
              if (sd_bus_message_read_basic(msg, 'd', &dlen) >= 0)
                cur.lengthSec = std::max(0.0, dlen / 1e6);
            }
            sd_bus_message_exit_container(msg);
          }
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else {
        sd_bus_message_skip(msg, "v");
      }
    }
    sd_bus_message_exit_container(msg);
  }
  sd_bus_message_exit_container(msg);
}

bool parsePlayerPropsDict(sd_bus_message *msg, MprisState &cur,
                          bool &touched) {
  if (sd_bus_message_enter_container(msg, 'a', "{sv}") < 0)
    return false;
  while (sd_bus_message_enter_container(msg, 'e', "sv") > 0) {
    const char *prop = nullptr;
    if (sd_bus_message_read(msg, "s", &prop) > 0 && prop) {
      if (std::strcmp(prop, "PlaybackStatus") == 0) {
        const char *v = nullptr;
        if (sd_bus_message_read(msg, "v", "s", &v) > 0 && v) {
          cur.isPlaying = (std::strcmp(v, "Playing") == 0);
          touched = true;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(prop, "CanSeek") == 0) {
        int b = 0;
        if (sd_bus_message_read(msg, "v", "b", &b) > 0) {
          cur.canSeek = (b != 0);
          touched = true;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(prop, "Position") == 0) {
        int64_t posUsec = 0;
        if (sd_bus_message_read(msg, "v", "x", &posUsec) > 0) {
          cur.positionSec = std::max(0.0, static_cast<double>(posUsec) / 1e6);
          touched = true;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else if (std::strcmp(prop, "Metadata") == 0) {
        if (sd_bus_message_enter_container(msg, 'v', "a{sv}") >= 0) {
          parseMetadataDict(msg, cur);
          sd_bus_message_exit_container(msg);
          touched = true;
        } else {
          sd_bus_message_skip(msg, "v");
        }
      } else {
        sd_bus_message_skip(msg, "v");
      }
    }
    sd_bus_message_exit_container(msg);
  }
  sd_bus_message_exit_container(msg);
  return true;
}

struct MprisRefreshResult {
  std::vector<MprisState> players;
  std::unordered_map<std::string, std::string> ownerToName;
};

} // namespace

MprisService::MprisService(ProcessRunner &runner) : runner_(runner) {}

MprisService::~MprisService() {
  *alive_ = false;
  if (propMatchSlot_) {
    sd_bus_slot_unref(propMatchSlot_);
    propMatchSlot_ = nullptr;
  }
  if (seekMatchSlot_) {
    sd_bus_slot_unref(seekMatchSlot_);
    seekMatchSlot_ = nullptr;
  }
  if (ownerMatchSlot_) {
    sd_bus_slot_unref(ownerMatchSlot_);
    ownerMatchSlot_ = nullptr;
  }
  if (bus_) {
    sd_bus_unref(bus_);
    bus_ = nullptr;
  }
}

void MprisService::init(bool filterDuplicates) {
  filterDuplicates_ = filterDuplicates;
  if (!bus_) {
    if (sd_bus_open_user(&bus_) >= 0 && bus_) {
      auto propCb = [](sd_bus_message *m, void *u, sd_bus_error *) -> int {
        auto *self = static_cast<MprisService *>(u);
        if (m)
          self->handlePropertiesChanged(m);
        return 0;
      };
      auto seekCb = [](sd_bus_message *m, void *u, sd_bus_error *) -> int {
        auto *self = static_cast<MprisService *>(u);
        if (m)
          self->handleSeeked(m);
        return 0;
      };
      auto ownerCb = [](sd_bus_message *m, void *u, sd_bus_error *) -> int {
        auto *self = static_cast<MprisService *>(u);
        if (m)
          self->handleNameOwnerChanged(m);
        return 0;
      };
      sd_bus_add_match_async(
          bus_, &propMatchSlot_,
          "type='signal',interface='org.freedesktop.DBus.Properties',"
          "member='PropertiesChanged',path='/org/mpris/MediaPlayer2'",
          propCb, nullptr, this);
      sd_bus_add_match_async(
          bus_, &seekMatchSlot_,
          "type='signal',interface='org.mpris.MediaPlayer2.Player',"
          "member='Seeked',path='/org/mpris/MediaPlayer2'",
          seekCb, nullptr, this);
      sd_bus_add_match_async(
          bus_, &ownerMatchSlot_,
          "type='signal',sender='org.freedesktop.DBus',"
          "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
          "arg0namespace='org.mpris.MediaPlayer2'",
          ownerCb, nullptr, this);
      sd_bus_flush(bus_);
    } else {
      bus_ = nullptr;
    }
  }
  refresh();
  nextPollMs_ = steadyNowMs() + (fastPoll_ ? 1500 : 5000);
}

int MprisService::busFd() const {
  return bus_ ? sd_bus_get_fd(bus_) : -1;
}

void MprisService::processBusEvents() {
  if (!bus_)
    return;
  while (sd_bus_process(bus_, nullptr) > 0) {
  }
}

void MprisService::setFastPoll(bool fast) {
  if (fastPoll_ == fast)
    return;
  fastPoll_ = fast;
  if (fast) {
    nextPollMs_ = std::min(nextPollMs_, steadyNowMs() + 250);
  }
}

void MprisService::scheduleFollowUpRefresh(uint64_t delayMs) {
  uint64_t at = steadyNowMs() + delayMs;
  if (followUpRefreshMs_ == 0 || at < followUpRefreshMs_)
    followUpRefreshMs_ = at;
}

void MprisService::recomputeBestState() {
  MprisState best{};
  for (const auto &cur : players_) {
    if (!best.hasPlayer || (cur.isPlaying && !best.isPlaying)) {
      best = cur;
      if (best.isPlaying)
        break;
    }
  }
  state_ = std::move(best);
}

void MprisService::handlePropertiesChanged(sd_bus_message *m) {
  const char *iface = nullptr;
  if (sd_bus_message_read(m, "s", &iface) <= 0 || !iface)
    return;
  if (std::strcmp(iface, "org.mpris.MediaPlayer2.Player") != 0)
    return;

  const char *sender = sd_bus_message_get_sender(m);
  if (!sender || !*sender) {
    refresh();
    return;
  }
  auto oit = ownerToName_.find(sender);
  if (oit == ownerToName_.end()) {
    refresh();
    return;
  }
  MprisState *target = nullptr;
  for (auto &p : players_) {
    if (p.dbusName == oit->second) {
      target = &p;
      break;
    }
  }
  if (!target) {
    refresh();
    return;
  }

  bool touched = false;
  parsePlayerPropsDict(m, *target, touched);

  bool needRefresh = false;
  if (sd_bus_message_enter_container(m, 'a', "s") >= 0) {
    const char *inv = nullptr;
    while (sd_bus_message_read(m, "s", &inv) > 0 && inv) {
      if (std::strcmp(inv, "Metadata") == 0 ||
          std::strcmp(inv, "PlaybackStatus") == 0 ||
          std::strcmp(inv, "CanSeek") == 0) {
        needRefresh = true;
      }
    }
    sd_bus_message_exit_container(m);
  }

  if (touched) {
    recomputeBestState();
    if (onChanged)
      onChanged();
  }
  if (needRefresh)
    refresh();
}

void MprisService::handleSeeked(sd_bus_message *m) {
  int64_t posUsec = 0;
  if (sd_bus_message_read(m, "x", &posUsec) <= 0)
    return;
  const char *sender = sd_bus_message_get_sender(m);
  if (!sender || !*sender)
    return;
  auto oit = ownerToName_.find(sender);
  if (oit == ownerToName_.end()) {
    refresh();
    return;
  }
  double posSec = std::max(0.0, static_cast<double>(posUsec) / 1e6);
  bool found = false;
  for (auto &p : players_) {
    if (p.dbusName == oit->second) {
      p.positionSec = posSec;
      found = true;
    }
  }
  if (found) {
    if (state_.dbusName == oit->second)
      state_.positionSec = posSec;
    if (onChanged)
      onChanged();
  } else {
    refresh();
  }
}

void MprisService::handleNameOwnerChanged(sd_bus_message *m) {
  const char *name = nullptr;
  const char *oldOwner = nullptr;
  const char *newOwner = nullptr;
  if (sd_bus_message_read(m, "sss", &name, &oldOwner, &newOwner) <= 0 || !name)
    return;
  if (oldOwner && *oldOwner)
    ownerToName_.erase(oldOwner);
  if (newOwner && *newOwner)
    ownerToName_[newOwner] = name;
  refresh();
}

bool MprisService::isRealPlayer(const std::string &name, bool hasPlasma) const {
  if (!filterDuplicates_)
    return true;
  if (hasPlasma &&
      (name.rfind("org.mpris.MediaPlayer2.firefox", 0) == 0 ||
       name.rfind("org.mpris.MediaPlayer2.chromium", 0) == 0))
    return false;
  if (name.rfind("org.mpris.MediaPlayer2.playerctld", 0) == 0)
    return false;
  return true;
}

std::vector<MprisState>
MprisService::filterDuplicatePlayers(const std::vector<MprisState> &raw) const {
  if (!filterDuplicates_)
    return raw;
  std::vector<MprisState> filtered;
  std::vector<bool> used(raw.size(), false);
  for (size_t i = 0; i < raw.size(); ++i) {
    if (used[i])
      continue;
    std::vector<size_t> group = {i};
    const auto &p1 = raw[i];
    for (size_t j = i + 1; j < raw.size(); ++j) {
      if (used[j])
        continue;
      const auto &p2 = raw[j];
      bool titleMatch = !p1.trackTitle.empty() && !p2.trackTitle.empty() &&
                        (p1.trackTitle.find(p2.trackTitle) != std::string::npos ||
                         p2.trackTitle.find(p1.trackTitle) != std::string::npos);
      bool timeMatch = p1.lengthSec > 1.0 && p2.lengthSec > 1.0 &&
                       std::abs(p1.positionSec - p2.positionSec) <= 2.0 &&
                       std::abs(p1.lengthSec - p2.lengthSec) <= 2.0;
      if (titleMatch || timeMatch)
        group.push_back(j);
    }
    size_t chosen = group[0];
    for (size_t idx : group) {
      if (!raw[idx].artUrl.empty()) {
        chosen = idx;
        break;
      }
    }
    filtered.push_back(raw[chosen]);
    for (size_t idx : group)
      used[idx] = true;
  }
  return filtered;
}

void MprisService::refresh() {
  if (inFlight_) {
    refreshPending_ = true;
    return;
  }
  inFlight_ = true;
  auto alive = alive_;
  auto result = std::make_shared<MprisRefreshResult>();

  runner_.runJob(
      [result]() {
        std::lock_guard<std::mutex> lock(gMprisBusMutex);
        sd_bus *bus = acquireMprisUserBus();
        if (!bus)
          return;

        sd_bus_message *reply = nullptr;
        if (sd_bus_call_method(bus, "org.freedesktop.DBus",
                               "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "ListNames", nullptr, &reply, "") < 0) {
          resetMprisUserBus();
          return;
        }

        std::vector<std::string> names;
        if (sd_bus_message_enter_container(reply, 'a', "s") >= 0) {
          const char *s = nullptr;
          while (sd_bus_message_read(reply, "s", &s) > 0) {
            std::string name(s);
            if (name.rfind("org.mpris.MediaPlayer2.", 0) == 0) {
              names.push_back(std::move(name));
            }
          }
          sd_bus_message_exit_container(reply);
        }
        sd_bus_message_unref(reply);

        for (const auto &p : names) {
          MprisState cur{};
          cur.hasPlayer = true;
          cur.dbusName = p;

          sd_bus_message *ownerMsg = nullptr;
          if (sd_bus_call_method(bus, "org.freedesktop.DBus",
                                 "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                 "GetNameOwner", nullptr, &ownerMsg, "s",
                                 p.c_str()) >= 0 &&
              ownerMsg) {
            const char *owner = nullptr;
            if (sd_bus_message_read(ownerMsg, "s", &owner) > 0 && owner &&
                *owner) {
              result->ownerToName[owner] = p;
            }
            sd_bus_message_unref(ownerMsg);
          }

          char *identity = nullptr;
          if (sd_bus_get_property_string(
                  bus, p.c_str(), "/org/mpris/MediaPlayer2",
                  "org.mpris.MediaPlayer2", "Identity", nullptr,
                  &identity) >= 0 &&
              identity) {
            cur.identity = identity;
            free(identity);
          }

          // Single GetAll roundtrip fetches PlaybackStatus, CanSeek, Position, Metadata.
          sd_bus_message *propsMsg = nullptr;
          if (sd_bus_call_method(bus, p.c_str(), "/org/mpris/MediaPlayer2",
                                 "org.freedesktop.DBus.Properties", "GetAll",
                                 nullptr, &propsMsg, "s",
                                 "org.mpris.MediaPlayer2.Player") >= 0 &&
              propsMsg) {
            bool touched = false;
            parsePlayerPropsDict(propsMsg, cur, touched);
            sd_bus_message_unref(propsMsg);
          }

          result->players.push_back(std::move(cur));
        }
      },
      [this, alive, result]() {
        if (!*alive)
          return;
        inFlight_ = false;
        ownerToName_ = std::move(result->ownerToName);
        bool hasPlasma = false;
        for (const auto &p : result->players) {
          if (p.dbusName.rfind(
                  "org.mpris.MediaPlayer2.plasma-browser-integration", 0) == 0)
            hasPlasma = true;
        }
        std::vector<MprisState> kept;
        for (const auto &p : result->players) {
          if (isRealPlayer(p.dbusName, hasPlasma))
            kept.push_back(p);
        }
        std::vector<MprisState> nextPlayers = filterDuplicatePlayers(kept);
        MprisState best{};
        for (const auto &cur : nextPlayers) {
          if (!best.hasPlayer || (cur.isPlaying && !best.isPlaying)) {
            best = cur;
            if (best.isPlaying)
              break;
          }
        }
        auto mprisEq = [&](const MprisState &a, const MprisState &b) {
          if (a.hasPlayer != b.hasPlayer || a.isPlaying != b.isPlaying ||
              a.canSeek != b.canSeek || a.dbusName != b.dbusName ||
              a.identity != b.identity || a.trackId != b.trackId ||
              a.artUrl != b.artUrl || a.trackTitle != b.trackTitle ||
              a.trackArtist != b.trackArtist || a.trackAlbum != b.trackAlbum ||
              std::abs(a.lengthSec - b.lengthSec) > 0.05) {
            return false;
          }
          double posTol = fastPoll_ ? 0.05 : 0.4;
          return std::abs(a.positionSec - b.positionSec) <= posTol;
        };
        bool changed = (nextPlayers.size() != players_.size()) ||
                       !mprisEq(state_, best);
        if (!changed) {
          for (size_t i = 0; i < nextPlayers.size(); ++i) {
            if (!mprisEq(players_[i], nextPlayers[i])) {
              changed = true;
              break;
            }
          }
        }
        players_ = std::move(nextPlayers);
        state_ = std::move(best);
        if (changed && onChanged)
          onChanged();
        if (refreshPending_) {
          refreshPending_ = false;
          refresh();
        }
      });
}

void MprisService::callMethod(const char *method,
                              const std::string &dbusName) {
  std::string target = dbusName.empty() ? state_.dbusName : dbusName;
  if (target.empty())
    return;
  if (std::strcmp(method, "PlayPause") == 0) {
    for (auto &p : players_) {
      if (p.dbusName == target)
        p.isPlaying = !p.isPlaying;
    }
    if (state_.dbusName == target)
      state_.isPlaying = !state_.isPlaying;
    if (onChanged)
      onChanged();
  }

  if (bus_) {
    sd_bus_message *msg = nullptr;
    if (sd_bus_message_new_method_call(
            bus_, &msg, target.c_str(), "/org/mpris/MediaPlayer2",
            "org.mpris.MediaPlayer2.Player", method) >= 0 &&
        msg) {
      auto replyCb = [](sd_bus_message *, void *u, sd_bus_error *) -> int {
        auto *self = static_cast<MprisService *>(u);
        self->scheduleFollowUpRefresh(120);
        return 0;
      };
      int r = sd_bus_call_async(bus_, nullptr, msg, replyCb, this, 500000ULL);
      sd_bus_message_unref(msg);
      if (r >= 0) {
        sd_bus_flush(bus_);
        return;
      }
    }
  }

  std::string mName(method);
  auto alive = alive_;
  runner_.runJob(
      [target, mName]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0 || !bus)
          return;
        sd_bus_set_method_call_timeout(bus, 500000ULL);
        sd_bus_call_method(bus, target.c_str(), "/org/mpris/MediaPlayer2",
                           "org.mpris.MediaPlayer2.Player", mName.c_str(),
                           nullptr, nullptr, "");
        sd_bus_unref(bus);
      },
      [this, alive]() {
        if (!*alive)
          return;
        scheduleFollowUpRefresh(120);
      });
}

void MprisService::togglePlaying(const std::string &dbusName) {
  callMethod("PlayPause", dbusName);
}
void MprisService::next(const std::string &dbusName) {
  callMethod("Next", dbusName);
}
void MprisService::previous(const std::string &dbusName) {
  callMethod("Previous", dbusName);
}

void MprisService::seekTo(double positionSec, const std::string &dbusName) {
  std::string targetName = dbusName.empty() ? state_.dbusName : dbusName;
  if (targetName.empty())
    return;
  const MprisState *targetPlayer = nullptr;
  for (const auto &p : players_) {
    if (p.dbusName == targetName) {
      targetPlayer = &p;
      break;
    }
  }
  if (!targetPlayer)
    targetPlayer = &state_;

  double clamped =
      std::clamp(positionSec, 0.0, std::max(0.0, targetPlayer->lengthSec));
  int64_t posUsec = static_cast<int64_t>(std::llround(clamped * 1e6));
  int64_t deltaUsec = static_cast<int64_t>(
      std::llround((clamped - targetPlayer->positionSec) * 1e6));
  std::string trackId = targetPlayer->trackId;

  for (auto &p : players_) {
    if (p.dbusName == targetName)
      p.positionSec = clamped;
  }
  if (state_.dbusName == targetName)
    state_.positionSec = clamped;
  if (onChanged)
    onChanged();

  if (bus_) {
    sd_bus_message *msg = nullptr;
    bool useSetPos = (!trackId.empty() && trackId[0] == '/');
    int cr = sd_bus_message_new_method_call(
        bus_, &msg, targetName.c_str(), "/org/mpris/MediaPlayer2",
        "org.mpris.MediaPlayer2.Player", useSetPos ? "SetPosition" : "Seek");
    if (cr >= 0 && msg) {
      int ar = useSetPos
                   ? sd_bus_message_append(msg, "ox", trackId.c_str(), posUsec)
                   : sd_bus_message_append(msg, "x", deltaUsec);
      if (ar >= 0) {
        auto replyCb = [](sd_bus_message *, void *u, sd_bus_error *) -> int {
          auto *self = static_cast<MprisService *>(u);
          self->scheduleFollowUpRefresh(120);
          return 0;
        };
        int r = sd_bus_call_async(bus_, nullptr, msg, replyCb, this, 500000ULL);
        sd_bus_message_unref(msg);
        if (r >= 0) {
          sd_bus_flush(bus_);
          return;
        }
      } else {
        sd_bus_message_unref(msg);
      }
    }
  }

  auto alive = alive_;
  runner_.runJob(
      [targetName, trackId, posUsec, deltaUsec]() {
        sd_bus *bus = nullptr;
        if (sd_bus_open_user(&bus) < 0 || !bus)
          return;
        sd_bus_set_method_call_timeout(bus, 500000ULL);
        if (!trackId.empty() && trackId[0] == '/') {
          sd_bus_call_method(bus, targetName.c_str(), "/org/mpris/MediaPlayer2",
                             "org.mpris.MediaPlayer2.Player", "SetPosition",
                             nullptr, nullptr, "ox", trackId.c_str(), posUsec);
        } else {
          sd_bus_call_method(bus, targetName.c_str(), "/org/mpris/MediaPlayer2",
                             "org.mpris.MediaPlayer2.Player", "Seek", nullptr,
                             nullptr, "x", deltaUsec);
        }
        sd_bus_unref(bus);
      },
      [this, alive]() {
        if (!*alive)
          return;
        scheduleFollowUpRefresh(120);
      });
}

void MprisService::setSnapshotState(const MprisState &s) {
  state_ = s;
  players_.clear();
  if (s.hasPlayer)
    players_.push_back(s);
}

void MprisService::setSnapshotPlayers(std::vector<MprisState> list) {
  players_ = std::move(list);
  recomputeBestState();
}

void MprisService::tick(uint64_t nowMs) {
  if (followUpRefreshMs_ > 0 && nowMs >= followUpRefreshMs_) {
    followUpRefreshMs_ = 0;
    refresh();
  }
  if (nowMs >= nextPollMs_) {
    uint64_t interval = (fastPoll_ && state_.isPlaying) ? 1500 : 5000;
    nextPollMs_ = nowMs + interval;
    refresh();
  }
}

uint64_t MprisService::nextWakeupMs(uint64_t nowMs) const {
  uint64_t wake = (nextPollMs_ <= nowMs) ? 0 : (nextPollMs_ - nowMs);
  if (followUpRefreshMs_ > 0) {
    uint64_t f =
        (followUpRefreshMs_ <= nowMs) ? 0 : (followUpRefreshMs_ - nowMs);
    wake = std::min(wake, f);
  }
  return wake;
}

} // namespace lbar
