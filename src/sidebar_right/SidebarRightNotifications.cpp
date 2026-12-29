#include "sidebar_right/SidebarRightRenderInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace lbar::sr::detail {

void roundedRectCornersPath(cairo_t *cr, double x, double y, double w, double h,
                            double rTL, double rTR, double rBR, double rBL) {
  constexpr double kPi = 3.14159265358979323846;
  double maxR = std::min(w, h) * 0.5;
  rTL = std::clamp(rTL, 0.0, maxR);
  rTR = std::clamp(rTR, 0.0, maxR);
  rBR = std::clamp(rBR, 0.0, maxR);
  rBL = std::clamp(rBL, 0.0, maxR);
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + w - rTR, y + rTR, rTR, -0.5 * kPi, 0.0);
  cairo_arc(cr, x + w - rBR, y + h - rBR, rBR, 0.0, 0.5 * kPi);
  cairo_arc(cr, x + rBL, y + h - rBL, rBL, 0.5 * kPi, kPi);
  cairo_arc(cr, x + rTL, y + rTL, rTL, kPi, 1.5 * kPi);
  cairo_close_path(cr);
}

std::string decodeFileUriPath(const std::string &uriOrPath) {
  std::string path = uriOrPath;
  if (path.rfind("file://", 0) == 0)
    path = path.substr(7);
  std::string out;
  out.reserve(path.size());
  auto hexVal = [](char c) -> int {
    if (c >= '0' && c <= '9')
      return c - '0';
    if (c >= 'a' && c <= 'f')
      return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
      return 10 + (c - 'A');
    return -1;
  };
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i] == '%' && i + 2 < path.size()) {
      int hi = hexVal(path[i + 1]);
      int lo = hexVal(path[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(path[i]);
  }
  return out;
}

cairo_surface_t *loadNotifImage(const IconTheme &icons,
                                const std::string &imagePath, int pixelSize) {
  if (imagePath.empty())
    return nullptr;
  std::string path = decodeFileUriPath(imagePath);
  if (path.empty())
    return nullptr;
  return const_cast<IconTheme &>(icons).getIconSurface(path, pixelSize);
}

void drawRoundedThumbnail(cairo_t *cr, cairo_surface_t *surf, const Rect &r,
                          double radius, double alpha) {
  if (!surf || r.w <= 1.0 || r.h <= 1.0 || alpha <= 0.01)
    return;
  int sw = cairo_image_surface_get_width(surf);
  int sh = cairo_image_surface_get_height(surf);
  if (sw <= 0 || sh <= 0)
    return;
  cairo_save(cr);
  lui::roundedRectPath(cr, r.x, r.y, r.w, r.h, radius);
  cairo_clip(cr);
  double sc =
      std::max(r.w / static_cast<double>(sw), r.h / static_cast<double>(sh));
  double dw = sw * sc;
  double dh = sh * sc;
  cairo_translate(cr, r.x + (r.w - dw) * 0.5, r.y + (r.h - dh) * 0.5);
  cairo_scale(cr, sc, sc);
  cairo_set_source_surface(cr, surf, 0.0, 0.0);
  cairo_paint_with_alpha(cr, std::clamp(alpha, 0.0, 1.0));
  cairo_restore(cr);
}

std::string flattenPreviewText(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  bool inWs = true;
  for (unsigned char ch : s) {
    if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
      if (!inWs) {
        out.push_back(' ');
        inWs = true;
      }
    } else {
      out.push_back(static_cast<char>(ch));
      inWs = false;
    }
  }
  while (!out.empty() && out.back() == ' ')
    out.pop_back();
  return out;
}

void drawCenterNotifications(cairo_t *cr, const BarServices &svc,
                             const Rect &area, SidebarRightViewState &vs,
                             double opacity, uint64_t nowMs) {
  if (opacity <= 0.01 || area.h <= 55.0)
    return;
  const auto &ap = svc.cfg.appearance();
  cairo_save(cr);
  if (opacity < 0.999) {
    cairo_push_group(cr);
  }

  double pad = 2.0;
  double statusH = 38.0;
  Rect listRect{area.x + pad, area.y + pad, area.w - pad * 2.0,
                std::max(0.0, area.h - pad * 2.0 - statusH - 8.0)};
  vs.notifListRect = listRect;

  auto pushClippedHit = [&](SidebarRightViewState &v, SrHitKind kind,
                            const Rect &r, const Rect &clipA,
                            const Rect *clipB = nullptr, int index = -1,
                            const std::string &strData = "", int animId = 0) {
    double x0 = std::max(r.x, clipA.x);
    double y0 = std::max(r.y, clipA.y);
    double x1 = std::min(r.x + r.w, clipA.x + clipA.w);
    double y1 = std::min(r.y + r.h, clipA.y + clipA.h);
    if (clipB) {
      x0 = std::max(x0, clipB->x);
      y0 = std::max(y0, clipB->y);
      x1 = std::min(x1, clipB->x + clipB->w);
      y1 = std::min(y1, clipB->y + clipB->h);
    }
    if (x1 > x0 && y1 > y0)
      pushHit(v, kind, Rect{x0, y0, x1 - x0, y1 - y0}, index, strData, animId);
  };

  const auto &notifs = svc.notifications.list();
  double emptyFrac = (vs.emptyPlaceholderFrac >= 0.0)
                         ? std::clamp(vs.emptyPlaceholderFrac, 0.0, 1.0)
                         : (notifs.empty() ? 1.0 : 0.0);

  if (!notifs.empty()) {
    cairo_save(cr);
    lui::roundedRectPath(cr, listRect.x, listRect.y, listRect.w, listRect.h,
                         ap.rounding.small);
    cairo_clip(cr);

    std::tm nowTm = svc.state.currentLocalTime();
    int64_t nowUnixMs = static_cast<int64_t>(std::mktime(&nowTm)) * 1000LL;
    auto allGroups = svc.notifications.groupsByApp();

    std::vector<NotificationGroupData> alertGroups;
    std::vector<NotificationGroupData> silentGroups;
    for (auto &g : allGroups) {
      bool isAlert = false;
      for (const auto *n : g.items) {
        if (toLowerCopy(n->urgency) != "low") {
          isAlert = true;
          break;
        }
      }
      if (isAlert)
        alertGroups.push_back(std::move(g));
      else
        silentGroups.push_back(std::move(g));
    }

    struct ItemLayout {
      const NotificationEntry *entry = nullptr;
      cairo_surface_t *thumb = nullptr;
      std::vector<const NotificationAction *> realActions;
      bool canExpand = false;
      bool itemExpanded = false;
      double itemExpFrac = 0.0;
      double fullBodyH = 0.0;
      double compactBodyH = 0.0;
      double shownBodyH = 0.0;
      double actionRowH = 0.0;
      double collapsedH = 0.0;
      double expandedH = 0.0;
      double drawH = 0.0;
      double stepAfter = 0.0;
      double dismissX = 0.0;
    };
    struct GroupLayout {
      NotificationGroupData g;
      double expFrac = 0.0;
      bool expanded = false;
      double swipeX = 0.0;
      double colHdrH = 22.0;
      double expHdrH = 22.0;
      double headerH = 22.0;
      double colH = 0.0;
      double expH = 0.0;
      double cardH = 0.0;
      double bodyTopGap = 6.0;
      double botPad = 14.0;
      double rTop = 20.0;
      double rBot = 20.0;
      std::vector<ItemLayout> items;
    };
    struct SectionLayout {
      std::string title;
      std::vector<GroupLayout> groups;
    };

    constexpr double kMetaPx = 13.0;
    constexpr double kTitlePx = 15.0;
    constexpr double kBodyPx = 14.0;
    constexpr double kActionPx = 14.0;
    constexpr double kCardRadius = 22.0;
    constexpr double kCardGap = 8.0;
    constexpr double kSectionGap = 10.0;
    constexpr double kSilentHdrH = 24.0;
    constexpr double kCardPad = 14.0;
    constexpr double kCardPadX = 16.0;
    constexpr double kCollapsedPadY = 14.0;
    constexpr double kExpandedPadY = 16.0;
    constexpr double kIconSz = 40.0;
    constexpr double kIconGap = 14.0;
    constexpr double kNotifPillH = 19.0;
    constexpr double kSplitSegW = 22.0;
    constexpr double kSplitGap = 2.0;
    constexpr double kSplitOuterR = kNotifPillH * 0.5;
    constexpr double kSplitInnerR = 3.5;
    constexpr double kTextCtrlGap = 12.0;
    constexpr double kTxOff = kCardPadX + kIconSz + kIconGap; // 70.0
    const double textColW = std::max(80.0, listRect.w - kTxOff - kCardPadX);
    constexpr double kPi = 3.14159265358979323846;

    std::vector<SectionLayout> sections;
    auto buildSection = [&](const std::string &title,
                            std::vector<NotificationGroupData> &rawGroups) {
      if (rawGroups.empty())
        return;
      SectionLayout sec;
      sec.title = title;
      size_t m = rawGroups.size();
      sec.groups.reserve(m);
      for (size_t i = 0; i < m; ++i) {
        GroupLayout gl;
        gl.g = std::move(rawGroups[i]);
        gl.rTop = kCardRadius;
        gl.rBot = kCardRadius;

        auto gExpIt = vs.notifGroupExpanded.find(gl.g.appName);
        gl.expanded = (gExpIt != vs.notifGroupExpanded.end()) && gExpIt->second;
        if (vs.useLiveAnims) {
          auto eit = vs.notifGroupExpandAnim.find(gl.g.appName);
          gl.expFrac = (eit != vs.notifGroupExpandAnim.end())
                           ? std::clamp(eit->second.value(), 0.0, 1.0)
                           : (gl.expanded ? 1.0 : 0.0);
        } else {
          gl.expFrac = gl.expanded ? 1.0 : 0.0;
        }

        double sw = 0.0;
        if (vs.notifSwipingGroup == gl.g.appName) {
          sw = vs.notifSwipeOffsetX;
        } else {
          auto sit = vs.notifGroupSwipeX.find(gl.g.appName);
          if (sit != vs.notifGroupSwipeX.end())
            sw = sit->second.value();
        }
        if (vs.clearCascadeProgress > 0.001) {
          double stagger =
              std::min(0.45, static_cast<double>(sections.size() * 2 + i) * 0.09);
          double ct =
              std::clamp((vs.clearCascadeProgress - stagger) / 0.55, 0.0, 1.0);
          sw += ct * ct * (listRect.w + 30.0);
        }
        gl.swipeX = sw;

        bool multi = (gl.g.items.size() > 1);
        size_t nItems = gl.g.items.size();
        if (multi) {
          gl.colHdrH = 20.0;
          gl.expHdrH = kIconSz + 2.0 * kCollapsedPadY;
          gl.headerH =
              gl.colHdrH * (1.0 - gl.expFrac) + gl.expHdrH * gl.expFrac;
          gl.bodyTopGap = 5.0 * (1.0 - gl.expFrac) + 2.0 * gl.expFrac;
          gl.botPad = kCardPad * (1.0 - gl.expFrac) + 0.0 * gl.expFrac;

          double itemsCollapsedH = 0.0;
          double itemsExpandedH = 0.0;
          for (size_t k = 0; k < nItems; ++k) {
            const auto *n = gl.g.items[nItems - 1 - k];
            ItemLayout il;
            il.entry = n;
            il.thumb = loadNotifImage(svc.icons, n->image, 36);
            for (const auto &a : n->actions) {
              std::string lowId = toLowerCopy(a.identifier);
              std::string lowTxt = toLowerCopy(a.text);
              if (!a.text.empty() && lowId != "default" && lowTxt != "default")
                il.realActions.push_back(&a);
            }
            il.fullBodyH =
                n->body.empty()
                    ? 0.0
                    : std::min(180.0,
                               ui::measureUiTextWrapped(n->body,
                                                        ap.fontFamily.main,
                                                        kBodyPx, textColW, 400)
                                   .y);
            il.compactBodyH = std::min(il.fullBodyH, 38.0);
            il.canExpand = true;
            auto iExpIt = vs.notifItemExpanded.find(n->id);
            il.itemExpanded = il.canExpand &&
                              (iExpIt != vs.notifItemExpanded.end()) &&
                              iExpIt->second;
            if (vs.useLiveAnims) {
              auto ieit = vs.notifItemExpandAnim.find(n->id);
              il.itemExpFrac =
                  (il.canExpand && ieit != vs.notifItemExpandAnim.end())
                      ? std::clamp(ieit->second.value(), 0.0, 1.0)
                      : (il.itemExpanded ? 1.0 : 0.0);
            } else {
              il.itemExpFrac = il.itemExpanded ? 1.0 : 0.0;
            }
            il.shownBodyH = il.compactBodyH * (1.0 - il.itemExpFrac) +
                            il.fullBodyH * il.itemExpFrac;
            il.actionRowH =
                (!il.realActions.empty()) ? (32.0 * il.itemExpFrac) : 0.0;
            double metaShiftH = 24.0 * il.itemExpFrac;
            double contentH =
                metaShiftH + 20.0 +
                (il.shownBodyH > 0.0 ? (4.0 + il.shownBodyH) : 0.0) +
                il.actionRowH;
            il.expandedH =
                12.0 + std::max(contentH, il.thumb ? 36.0 : 0.0) + 12.0;
            il.collapsedH = (k < 2) ? 18.0 : 0.0;
            il.drawH = il.collapsedH * (1.0 - gl.expFrac) +
                       il.expandedH * gl.expFrac;
            il.stepAfter =
                (k + 1 < nItems)
                    ? (((k < 1) ? 4.0 : 0.0) * (1.0 - gl.expFrac) +
                       2.0 * gl.expFrac)
                    : 0.0;
            auto dit = vs.notifItemDismissX.find(n->id);
            il.dismissX =
                (dit != vs.notifItemDismissX.end()) ? dit->second.value() : 0.0;
            if (k < 2) {
              if (k > 0)
                itemsCollapsedH += 4.0;
              itemsCollapsedH += il.collapsedH;
            }
            if (k > 0)
              itemsExpandedH += 2.0;
            itemsExpandedH += il.expandedH;
            gl.items.push_back(il);
          }
          gl.colH =
              (kCardPad + 1.0) + gl.colHdrH + 5.0 + itemsCollapsedH +
              (kCardPad + 1.0) + 2.0;
          gl.expH = gl.expHdrH + 2.0 + itemsExpandedH;
          gl.cardH = gl.colH * (1.0 - gl.expFrac) + gl.expH * gl.expFrac;
        } else {
          const auto *n = gl.g.items[0];
          ItemLayout il;
          il.entry = n;
          il.thumb = loadNotifImage(svc.icons, n->image, 64);
          for (const auto &a : n->actions) {
            std::string lowId = toLowerCopy(a.identifier);
            std::string lowTxt = toLowerCopy(a.text);
            if (!a.text.empty() && lowId != "default" && lowTxt != "default")
              il.realActions.push_back(&a);
          }
          il.fullBodyH =
              n->body.empty()
                  ? 0.0
                  : std::min(220.0,
                             ui::measureUiTextWrapped(n->body,
                                                      ap.fontFamily.main,
                                                      kBodyPx, textColW, 400)
                                 .y);
          il.compactBodyH = n->body.empty() ? 0.0 : 18.0;
          il.shownBodyH = il.compactBodyH * (1.0 - gl.expFrac) +
                          il.fullBodyH * gl.expFrac;
          il.actionRowH =
              (!il.realActions.empty()) ? (32.0 * gl.expFrac) : 0.0;
          auto dit = vs.notifItemDismissX.find(n->id);
          il.dismissX =
              (dit != vs.notifItemDismissX.end()) ? dit->second.value() : 0.0;
          gl.colHdrH = 22.0;
          gl.expHdrH = 22.0;
          gl.headerH =
              gl.colHdrH * (1.0 - gl.expFrac) + gl.expHdrH * gl.expFrac;
          double colLine2H = n->body.empty() ? 0.0 : 20.0;
          double colContentH = 20.0 + (colLine2H > 0.0 ? (3.0 + colLine2H) : 0.0);
          gl.colH = kCollapsedPadY * 2.0 + std::max(kIconSz, colContentH);
          double expContentH =
              22.0 + 5.0 + 20.0 +
              (il.fullBodyH > 0.0 ? (4.0 + il.fullBodyH + 2.0) : 0.0) +
              (il.thumb ? 72.0 : 0.0) + il.actionRowH;
          gl.expH = kExpandedPadY * 2.0 + std::max(kIconSz, expContentH);
          gl.cardH = gl.colH * (1.0 - gl.expFrac) + gl.expH * gl.expFrac;
          gl.items.push_back(il);
        }
        sec.groups.push_back(std::move(gl));
      }
      sections.push_back(std::move(sec));
    };

    buildSection("", alertGroups);
    buildSection("Silent", silentGroups);

    double totalH = 0.0;
    for (size_t si = 0; si < sections.size(); ++si) {
      if (si > 0)
        totalH += kSectionGap;
      if (!sections[si].title.empty())
        totalH += kSilentHdrH;
      for (size_t gi = 0; gi < sections[si].groups.size(); ++gi) {
        if (gi > 0)
          totalH += kCardGap;
        totalH += sections[si].groups[gi].cardH;
      }
    }
    vs.notifMaxScroll = std::max(0.0, totalH - listRect.h);
    vs.notifScrollY = std::clamp(vs.notifScrollY, 0.0, vs.notifMaxScroll);

    int globalGroupIdx = 0;
    int actionBtnSlot = 0;
    int itemExpSlot = 0;
    double cy = listRect.y - vs.notifScrollY;

    for (size_t si = 0; si < sections.size(); ++si) {
      const auto &sec = sections[si];
      if (si > 0)
        cy += kSectionGap;
      if (!sec.title.empty()) {
        if (cy + kSilentHdrH >= listRect.y - 2.0 &&
            cy <= listRect.y + listRect.h + 2.0) {
          ui::UiTextOptions so;
          so.family = ap.fontFamily.main;
          so.sizePx = kMetaPx;
          so.weight = 500;
          ui::drawUiText(cr, sec.title, ap.colors.colSubtext,
                         Rect{listRect.x + 10.0, cy, listRect.w - 20.0,
                              kSilentHdrH},
                         so);
        }
        cy += kSilentHdrH;
      }

      for (size_t gi = 0; gi < sec.groups.size(); ++gi) {
        const auto &gl = sec.groups[gi];
        const int gIdx = globalGroupIdx++;
        if (gi > 0)
          cy += kCardGap;

        Rect crRect{listRect.x + gl.swipeX, cy, listRect.w, gl.cardH};
        double fadeAlpha =
            std::clamp(1.0 - std::abs(gl.swipeX) / (listRect.w * 0.95), 0.0, 1.0);

        if (crRect.y + crRect.h >= listRect.y - 4.0 &&
            crRect.y <= listRect.y + listRect.h + 4.0 && fadeAlpha > 0.02) {
          auto pushCardHit = [&](SrHitKind kind, const Rect &r, int index = -1,
                                 const std::string &strData = "",
                                 int animId = 0) {
            pushClippedHit(vs, kind, r, listRect, &crRect, index, strData,
                           animId);
          };

          cairo_save(cr);
          if (fadeAlpha < 0.999)
            cairo_push_group(cr);

          bool hasCrit = false;
          for (const auto *n : gl.g.items) {
            if (n->urgency == "Critical") {
              hasCrit = true;
              break;
            }
          }
          bool multi = (gl.g.items.size() > 1);
          Color cardSurface = ap.m3.m3surfaceContainer;
          Color cardBg = hasCrit ? Color::mix(ap.colors.colErrorContainer,
                                              cardSurface, 0.35)
                                 : cardSurface;

          cairo_save(cr);
          roundedRectCornersPath(cr, crRect.x, crRect.y, crRect.w, crRect.h,
                                 gl.rTop, gl.rTop, gl.rBot, gl.rBot);
          if (!multi || gl.expFrac < 0.99) {
            Color bg = cardBg.withAlpha(cardBg.a *
                                        (multi ? (1.0 - gl.expFrac) : 1.0));
            lui::setColor(cr, bg);
            cairo_fill_preserve(cr);
          }
          cairo_clip(cr);

          // Connected header card for expanded multi-item groups
          if (multi && gl.expFrac > 0.02) {
            cairo_save(cr);
            roundedRectCornersPath(cr, crRect.x, crRect.y, crRect.w,
                                   gl.expHdrH, kCardRadius, kCardRadius, 5.0,
                                   5.0);
            lui::setColor(cr, cardBg.withAlpha(cardBg.a * gl.expFrac));
            cairo_fill(cr);
            cairo_restore(cr);
          }

          // Push group background hit first so inner buttons take priority
          pushCardHit(SrHitKind::NotifGroupCard, crRect, gIdx, gl.g.appName);

          // Left circular app icon (40x40: vertically centered when collapsed, top-left when expanded)
          double iconColY = crRect.y + (gl.colH - kIconSz) * 0.5;
          double iconExpY = multi ? (crRect.y + (gl.expHdrH - kIconSz) * 0.5)
                                  : (crRect.y + kExpandedPadY);
          double iconY = iconColY * (1.0 - gl.expFrac) + iconExpY * gl.expFrac;
          Rect iconR{crRect.x + kCardPadX, iconY, kIconSz, kIconSz};
          lui::drawRoundedRect(cr, iconR.x, iconR.y, iconR.w, iconR.h,
                               kIconSz * 0.5, ap.colors.colSecondaryContainer);
          cairo_surface_t *ico = nullptr;
          if (!gl.g.appIcon.empty()) {
            ico = const_cast<IconTheme &>(svc.icons)
                      .getIconSurface(gl.g.appIcon, 24);
          }
          if (ico) {
            int iw = cairo_image_surface_get_width(ico);
            int ih = cairo_image_surface_get_height(ico);
            if (iw > 0 && ih > 0) {
              cairo_save(cr);
              double sc = 24.0 / static_cast<double>(std::max(iw, ih));
              cairo_translate(cr, iconR.x + (kIconSz - iw * sc) * 0.5,
                              iconR.y + (kIconSz - ih * sc) * 0.5);
              cairo_scale(cr, sc, sc);
              cairo_set_source_surface(cr, ico, 0.0, 0.0);
              cairo_paint(cr);
              cairo_restore(cr);
            }
          } else {
            ui::drawSymbol(cr, "notifications", 19.0,
                           ap.colors.colOnSecondaryContainer,
                           iconR.x + kIconSz * 0.5, iconR.y + kIconSz * 0.5,
                           1.0);
          }

          double tx = crRect.x + kTxOff;
          double colHdrTopY = crRect.y + kCollapsedPadY;
          double hdrY = crRect.y + (multi ? ((kCardPad + 1.0) * (1.0 - gl.expFrac))
                                          : (kCollapsedPadY * (1.0 - gl.expFrac) +
                                             kExpandedPadY * gl.expFrac));
          (void)colHdrTopY;

          std::string timeStr =
              (gl.g.latestTimeMs > 0)
                  ? friendlyNotifTimeString(gl.g.latestTimeMs, nowUnixMs)
                  : formatTimeShort(gl.g.latestTimeMs, nowTm);
          std::string dotTime = " • " + timeStr;
          double timeW = ui::measureUiText(cr, dotTime, ap.fontFamily.main,
                                           kMetaPx, 500)
                             .x +
                         2.0;

          int expAid = kAnimNotifExpandBase + (gIdx % 18);
          Color expBaseBg = ap.m3.m3surfaceContainerLowest;
          Color expHoverBg =
              Color::mix(ap.colors.colOnSurface, expBaseBg, 0.10);
          Color expActiveBg =
              Color::mix(ap.colors.colOnSurface, expBaseBg, 0.20);
          Color expBg = stateBg(expBaseBg, expHoverBg, expActiveBg,
                                vs.hoverAnims.hover(expAid),
                                vs.hoverAnims.press(expAid));

          if (multi) {
            // Compact darker count + chevron pill (`N ⌄` / `N ^`)
            std::string cntBadge = std::to_string(gl.g.items.size());
            double cntTextW = ui::measureUiText(cr, cntBadge,
                                                ap.fontFamily.main, kMetaPx,
                                                600)
                                  .x;
            double expW = std::max(38.0, cntTextW + 22.0);
            double expH = kNotifPillH;
            Rect expR{crRect.x + crRect.w - kCardPadX - expW,
                      hdrY + (gl.headerH - expH) * 0.5, expW, expH};
            lui::drawRoundedRect(cr, expR.x, expR.y, expR.w, expR.h, expH * 0.5,
                                 expBg);
            ui::UiTextOptions cntO;
            cntO.family = ap.fontFamily.main;
            cntO.sizePx = kMetaPx;
            cntO.weight = 600;
            cntO.align = ui::Align::Center;
            ui::drawUiText(cr, cntBadge, ap.colors.colOnSurface,
                           Rect{expR.x + 4.0, expR.y,
                                std::max(10.0, expR.w - 19.0), expH},
                           cntO);
            ui::drawSymbol(cr, "keyboard_arrow_down", 14.0,
                           ap.colors.colOnSurface, expR.x + expR.w - 10.0,
                           expR.y + expH * 0.5, 0.0, -1, gl.expFrac * kPi);

            // Header: AppName • <time>
            double maxHdrW = std::max(24.0, (expR.x - 8.0) - tx);
            double nameAvail = std::max(16.0, maxHdrW - timeW);
            double nameW =
                std::min(nameAvail, ui::measureUiText(cr, gl.g.appName,
                                                      ap.fontFamily.main,
                                                      kMetaPx, 500)
                                            .x +
                                        2.0);
            ui::UiTextOptions hOpts;
            hOpts.family = ap.fontFamily.main;
            hOpts.sizePx = kMetaPx;
            hOpts.weight = 500;
            ui::drawUiText(cr, gl.g.appName, ap.colors.colOnSurfaceVariant,
                           Rect{tx, hdrY, nameW, gl.headerH}, hOpts);
            ui::UiTextOptions tOpts;
            tOpts.family = ap.fontFamily.main;
            tOpts.sizePx = kMetaPx;
            tOpts.weight = 500;
            ui::drawUiText(cr, dotTime, ap.colors.colOnSurfaceVariant,
                           Rect{tx + nameW, hdrY, timeW, gl.headerH}, tOpts);

            // Group expand pill hit (with ±4px padding, leaving 4px clear before item 0)
            Rect expHitR{expR.x - 4.0, expR.y - 4.0, expR.w + 8.0,
                         expR.h + 8.0};
            double maxExpBottom =
                std::min(crRect.y + crRect.h, hdrY + gl.headerH + 4.0);
            if (expHitR.y + expHitR.h > maxExpBottom)
              expHitR.h = std::max(0.0, maxExpBottom - expHitR.y);
            pushCardHit(SrHitKind::NotifGroupExpand, expHitR, gIdx,
                        gl.g.appName, expAid);

            // Group inner items
            double iy = hdrY + gl.headerH + gl.bodyTopGap;
            for (size_t k = 0; k < gl.items.size(); ++k) {
              const auto &il = gl.items[k];
              const auto &n = *il.entry;
              if (!gl.expanded && gl.expFrac < 0.02 && k >= 2)
                break;
              double itemAlpha = (k >= 2) ? gl.expFrac : 1.0;

              Rect itemR{crRect.x + il.dismissX, iy, crRect.w,
                         std::max(1.0, il.drawH)};

              // Each expanded item renders with connected M3 grouped radii
              if (gl.expFrac > 0.02) {
                double irTop = 5.0;
                double irBot = (k + 1 == gl.items.size()) ? 18.0 : 5.0;
                Color itemBg = (n.urgency == "Critical")
                                   ? Color::mix(ap.colors.colErrorContainer,
                                                cardSurface, 0.35)
                                   : cardSurface;
                cairo_save(cr);
                roundedRectCornersPath(cr, itemR.x, itemR.y, itemR.w, itemR.h,
                                       irTop, irTop, irBot, irBot);
                lui::setColor(
                    cr, itemBg.withAlpha(itemBg.a * gl.expFrac * itemAlpha));
                cairo_fill(cr);
                cairo_restore(cr);
              }

              // Collapsed preview lines (up to 2 compact lines)
              if (gl.expFrac < 0.65 && k < 2) {
                double colOp =
                    std::clamp(1.0 - gl.expFrac / 0.65, 0.0, 1.0) * itemAlpha;
                if (n.body.empty()) {
                  ui::UiTextOptions so;
                  so.family = ap.fontFamily.main;
                  so.sizePx = kTitlePx;
                  so.weight = 500;
                  so.alpha = colOp;
                  ui::drawUiText(cr, n.summary, ap.colors.colOnSurface,
                                 Rect{tx + il.dismissX, iy, textColW, 19.0},
                                 so);
                } else {
                  double sumW =
                      std::min(textColW * 0.56,
                               ui::measureUiText(cr, n.summary,
                                                 ap.fontFamily.main, kTitlePx,
                                                 500)
                                       .x +
                                   6.0);
                  ui::UiTextOptions so;
                  so.family = ap.fontFamily.main;
                  so.sizePx = kTitlePx;
                  so.weight = 500;
                  so.alpha = colOp;
                  ui::drawUiText(cr, n.summary, ap.colors.colOnSurface,
                                 Rect{tx + il.dismissX, iy, sumW, 19.0}, so);
                  ui::UiTextOptions bo;
                  bo.family = ap.fontFamily.main;
                  bo.sizePx = kBodyPx;
                  bo.weight = 500;
                  bo.alpha = colOp;
                  ui::drawUiText(cr, flattenPreviewText(n.body),
                                 ap.colors.colOnSurfaceVariant,
                                 Rect{tx + il.dismissX + sumW, iy,
                                      std::max(10.0, textColW - sumW), 19.0},
                                 bo);
                }
              }

              // Expanded inner notification row
              if (gl.expFrac > 0.15) {
                double eOp =
                    std::clamp((gl.expFrac - 0.15) / 0.85, 0.0, 1.0) *
                    itemAlpha;
                double rowTopY = iy + 12.0;
                double rowTx = tx + il.dismissX;

                // Push row hit first so action/close/chevron sit on top (only when expandable)
                if (gl.expFrac > 0.35 && il.canExpand) {
                  pushCardHit(SrHitKind::NotifItemExpand, itemR, n.id, "", 0);
                }

                // Optional 36x36 rounded-square thumbnail in the left icon column
                if (il.thumb) {
                  Rect thumbR{crRect.x + kCardPadX + il.dismissX, rowTopY,
                              kIconSz, kIconSz};
                  drawRoundedThumbnail(cr, il.thumb, thumbR, 8.0, eOp);
                }

                // Top-right M3 split button: ( ⌄ | × ) matching exact kNotifPillH height
                double ctrlY = rowTopY + (20.0 - kNotifPillH) * 0.5;
                Rect closeR{rowTx + textColW - kSplitSegW, ctrlY, kSplitSegW,
                            kNotifPillH};
                Rect subChevR{closeR.x - kSplitGap - kSplitSegW, ctrlY,
                              kSplitSegW, kNotifPillH};

                int cAid = kAnimNotifCloseBase + (actionBtnSlot++ % 28);
                int subExpAid =
                    kAnimNotifItemExpandBase + (itemExpSlot++ % 100);
                double cH = vs.hoverAnims.hover(cAid);
                double cP = vs.hoverAnims.press(cAid);
                Color closeBg = stateBg(expBaseBg, expHoverBg, expActiveBg, cH,
                                        cP);
                cairo_save(cr);
                roundedRectCornersPath(cr, closeR.x, closeR.y, closeR.w,
                                       closeR.h,
                                       il.canExpand ? kSplitInnerR
                                                    : kSplitOuterR,
                                       kSplitOuterR, kSplitOuterR,
                                       il.canExpand ? kSplitInnerR
                                                    : kSplitOuterR);
                lui::setColor(cr, closeBg.withAlpha(closeBg.a * eOp));
                cairo_fill(cr);
                cairo_restore(cr);
                ui::drawSymbol(cr, "close", 13.0,
                               ap.colors.colOnSurfaceVariant.withAlpha(eOp),
                               closeR.x + closeR.w * 0.5,
                               closeR.y + closeR.h * 0.5, 0.0);

                if (il.canExpand) {
                  Color subChevBg = stateBg(expBaseBg, expHoverBg, expActiveBg,
                                            vs.hoverAnims.hover(subExpAid),
                                            vs.hoverAnims.press(subExpAid));
                  cairo_save(cr);
                  roundedRectCornersPath(cr, subChevR.x, subChevR.y,
                                         subChevR.w, subChevR.h, kSplitOuterR,
                                         kSplitInnerR, kSplitInnerR,
                                         kSplitOuterR);
                  lui::setColor(cr, subChevBg.withAlpha(subChevBg.a * eOp));
                  cairo_fill(cr);
                  cairo_restore(cr);
                  ui::drawSymbol(cr, "keyboard_arrow_down", 14.0,
                                 ap.colors.colOnSurfaceVariant.withAlpha(eOp),
                                 subChevR.x + subChevR.w * 0.5,
                                 subChevR.y + subChevR.h * 0.5, 0.0, -1,
                                 il.itemExpFrac * kPi);
                }

                // Smoothly animated metadata shift driven by il.itemExpFrac (0.0 -> 1.0)
                std::string itemTime =
                    (n.timeMs > 0)
                        ? friendlyNotifTimeString(n.timeMs, nowUnixMs)
                        : "";
                std::string dotItemTime =
                    itemTime.empty() ? "" : (" • " + itemTime);
                double leftMostCtrlX = il.canExpand ? subChevR.x : closeR.x;
                double maxSubW =
                    std::max(30.0, (leftMostCtrlX - kTextCtrlGap) - rowTx);
                double clampedItemT = std::clamp(il.itemExpFrac, 0.0, 1.0);
                double metaShift = 24.0 * clampedItemT;
                double itTimeW =
                    dotItemTime.empty()
                        ? 0.0
                        : ui::measureUiText(cr, dotItemTime, ap.fontFamily.main,
                                            kMetaPx, 500)
                                  .x +
                              2.0;
                double colSumAvail = std::max(16.0, maxSubW - itTimeW);
                double colSumW =
                    std::min(colSumAvail, ui::measureUiText(cr, n.summary,
                                                            ap.fontFamily.main,
                                                            kTitlePx, 500)
                                                  .x +
                                              2.0);
                double titleW = colSumW * (1.0 - clampedItemT) +
                                textColW * clampedItemT;
                double titleY = rowTopY + metaShift;

                ui::UiTextOptions so;
                so.family = ap.fontFamily.main;
                so.sizePx = kTitlePx;
                so.weight = 500;
                so.alpha = eOp;
                ui::drawUiText(cr, n.summary, ap.colors.colOnSurface,
                               Rect{rowTx, titleY, titleW, 20.0}, so);

                std::string timeLabel =
                    (il.itemExpFrac < 0.5)
                        ? dotItemTime
                        : (itemTime.empty() ? gl.g.appName : itemTime);
                if (!timeLabel.empty()) {
                  double timeX = (rowTx + colSumW) * (1.0 - il.itemExpFrac) +
                                 rowTx * il.itemExpFrac;
                  double timeBoxW = itTimeW * (1.0 - il.itemExpFrac) +
                                    maxSubW * il.itemExpFrac;
                  ui::UiTextOptions to;
                  to.family = ap.fontFamily.main;
                  to.sizePx = kMetaPx;
                  to.weight = 500;
                  to.alpha = eOp;
                  ui::drawUiText(cr, timeLabel, ap.colors.colOnSurfaceVariant,
                                 Rect{timeX, rowTopY,
                                      std::max(16.0, timeBoxW), 18.0},
                                 to);
                }

                // Wrapped body
                double curY = rowTopY + metaShift + 20.0;
                if (il.shownBodyH > 0.0 && !n.body.empty()) {
                  curY += 3.0;
                  ui::UiTextOptions bo;
                  bo.family = ap.fontFamily.main;
                  bo.sizePx = kBodyPx;
                  bo.weight = 500;
                  bo.wrap = true;
                  bo.maxLines = (il.itemExpFrac > 0.3) ? 10 : 2;
                  bo.elideRight = true;
                  bo.alpha = eOp;
                  ui::drawUiText(
                      cr, n.body, ap.colors.colOnSurfaceVariant,
                      Rect{rowTx, curY, textColW, il.shownBodyH + 2.0}, bo);
                  curY += il.shownBodyH;
                }

                // Clean flat primary text action buttons (real D-Bus actions only)
                if (il.actionRowH > 16.0 && !il.realActions.empty()) {
                  double actH = std::max(22.0, il.actionRowH - 6.0);
                  double actY = curY + 5.0;
                  double actOp =
                      eOp * std::clamp((il.actionRowH - 16.0) / 14.0, 0.0, 1.0);
                  double actFontPx = kActionPx;
                  double ax = rowTx;
                  for (const auto *act : il.realActions) {
                    int aAid = kAnimNotifActionBase + (actionBtnSlot++ % 200);
                    double tw = ui::measureUiText(cr, act->text,
                                                  ap.fontFamily.main,
                                                  actFontPx, 600)
                                    .x +
                                4.0;
                    double maxAW = std::max(24.0, (rowTx + textColW) - ax);
                    Rect aR{ax, actY, std::min(tw, maxAW), actH};
                    double aH = vs.hoverAnims.hover(aAid);
                    double aP = vs.hoverAnims.press(aAid);
                    if (aH > 0.01 || aP > 0.01) {
                      Color aBg = stateBg(Color{0, 0, 0, 0},
                                          ap.colors.colPrimary.withAlpha(0.12),
                                          ap.colors.colPrimary.withAlpha(0.20),
                                          aH, aP);
                      lui::drawRoundedRect(cr, aR.x - 6.0, aR.y, aR.w + 12.0,
                                           aR.h, 6.0,
                                           aBg.withAlpha(aBg.a * actOp));
                    }
                    ui::UiTextOptions ao;
                    ao.family = ap.fontFamily.main;
                    ao.sizePx = actFontPx;
                    ao.weight = 600;
                    ao.align = ui::Align::Left;
                    ao.alpha = actOp;
                    ui::drawUiText(cr, act->text, ap.colors.colPrimary, aR, ao);
                    if (gl.expFrac > 0.35 && il.itemExpFrac > 0.35) {
                      pushCardHit(SrHitKind::NotifAction, aR, n.id,
                                  act->identifier, aAid);
                    }
                    ax += aR.w + 14.0;
                  }
                }

                // Top-row close and optional per-item chevron hits sit above the row hit
                if (gl.expFrac > 0.35) {
                  pushCardHit(SrHitKind::NotifClose, closeR, n.id, "", cAid);
                  if (il.canExpand) {
                    Rect subChevHitR{subChevR.x - 3.0, subChevR.y - 3.0,
                                     subChevR.w + 6.0, subChevR.h + 6.0};
                    pushClippedHit(vs, SrHitKind::NotifItemExpand, subChevHitR,
                                   listRect, &itemR, n.id, "", subExpAid);
                  }
                }
              }

              iy += il.drawH + il.stepAfter;
            }
          } else {
            // Single-item notification card with top-right M3 split button ( ⌄ | × ) matching kNotifPillH
            const auto &il = gl.items[0];
            const auto &n = *il.entry;
            const double clampedT = std::clamp(gl.expFrac, 0.0, 1.0);
            const double ctrlY = hdrY + (20.0 - kNotifPillH) * 0.5;
            Rect closeR{crRect.x + crRect.w - kCardPadX - kSplitSegW, ctrlY,
                        kSplitSegW, kNotifPillH};
            Rect expR{closeR.x - kSplitGap - kSplitSegW, ctrlY, kSplitSegW,
                      kNotifPillH};

            int cAid = kAnimNotifCloseBase + (actionBtnSlot++ % 28);
            double cH = vs.hoverAnims.hover(cAid);
            double cP = vs.hoverAnims.press(cAid);
            Color closeBg = stateBg(expBaseBg, expHoverBg, expActiveBg, cH, cP);
            cairo_save(cr);
            roundedRectCornersPath(cr, closeR.x, closeR.y, closeR.w, closeR.h,
                                   kSplitInnerR, kSplitOuterR, kSplitOuterR,
                                   kSplitInnerR);
            lui::setColor(cr, closeBg);
            cairo_fill(cr);
            cairo_restore(cr);
            ui::drawSymbol(cr, "close", 13.0, ap.colors.colOnSurfaceVariant,
                           closeR.x + closeR.w * 0.5, closeR.y + closeR.h * 0.5,
                           0.0);
            pushCardHit(SrHitKind::NotifClose, closeR, n.id, "", cAid);

            cairo_save(cr);
            roundedRectCornersPath(cr, expR.x, expR.y, expR.w, expR.h,
                                   kSplitOuterR, kSplitInnerR, kSplitInnerR,
                                   kSplitOuterR);
            lui::setColor(cr, expBg);
            cairo_fill(cr);
            cairo_restore(cr);
            ui::drawSymbol(cr, "keyboard_arrow_down", 14.0,
                           ap.colors.colOnSurfaceVariant, expR.x + expR.w * 0.5,
                           expR.y + expR.h * 0.5, 0.0, -1, gl.expFrac * kPi);

            // Reserve full width of right-side controls + gap + text margin once
            double colAvailW =
                std::max(40.0, (expR.x - kTextCtrlGap) - tx);
            if (il.thumb && clampedT < 0.65) {
              double colThumbOp = std::clamp(1.0 - clampedT / 0.65, 0.0, 1.0);
              Rect thumbR{expR.x - 8.0 - 36.0,
                          crRect.y + (gl.colH - 36.0) * 0.5, 36.0, 36.0};
              drawRoundedThumbnail(cr, il.thumb, thumbR, 8.0, colThumbOp);
              colAvailW = std::max(40.0, (thumbR.x - 8.0) - tx);
            }

            // Smoothly animated single-item metadata shift driven by clampedT
            double metaShift = 27.0 * clampedT;
            double colSumAvail = std::max(24.0, colAvailW - timeW);
            double colSumW =
                std::min(colSumAvail, ui::measureUiText(cr, n.summary,
                                                        ap.fontFamily.main,
                                                        kTitlePx, 500)
                                              .x +
                                          2.0);
            double titleW =
                colSumW * (1.0 - clampedT) + textColW * clampedT;
            double titleY = hdrY + metaShift;
            const std::string colSummary =
                (clampedT <= 0.01) ? flattenPreviewText(n.summary) : n.summary;
            ui::UiTextOptions so;
            so.family = ap.fontFamily.main;
            so.sizePx = kTitlePx;
            so.weight = 500;
            so.elideRight = true;
            ui::drawUiText(cr, colSummary, ap.colors.colOnSurface,
                           Rect{tx, titleY, titleW, 20.0}, so);

            double maxHdrW = std::max(24.0, (expR.x - kTextCtrlGap) - tx);
            std::string metaText =
                (clampedT < 0.5) ? dotTime : (gl.g.appName + dotTime);
            double metaX = (tx + colSumW) * (1.0 - clampedT) + tx * clampedT;
            double metaW = timeW * (1.0 - clampedT) + maxHdrW * clampedT;
            ui::UiTextOptions tOpts;
            tOpts.family = ap.fontFamily.main;
            tOpts.sizePx = kMetaPx;
            tOpts.weight = 500;
            tOpts.elideRight = (clampedT >= 0.5);
            ui::drawUiText(cr, metaText, ap.colors.colOnSurfaceVariant,
                           Rect{metaX, hdrY, std::max(16.0, metaW), 20.0},
                           tOpts);

            double curY = hdrY + metaShift + 20.0;
            if (!n.body.empty() && il.shownBodyH > 0.0) {
              curY += 3.0 + 1.0 * clampedT;
              double bodyW =
                  colAvailW * (1.0 - clampedT) + textColW * clampedT;
              bool collapsedBody = (clampedT <= 0.15);
              ui::UiTextOptions bo;
              bo.family = ap.fontFamily.main;
              bo.sizePx = kBodyPx;
              bo.weight = 500;
              bo.wrap = !collapsedBody;
              bo.maxLines = collapsedBody ? 1 : 10;
              bo.elideRight = true;
              ui::drawUiText(cr,
                             collapsedBody ? flattenPreviewText(n.body)
                                           : n.body,
                             ap.colors.colOnSurfaceVariant,
                             Rect{tx, curY, bodyW,
                                  collapsedBody ? 20.0 : (il.shownBodyH + 2.0)},
                             bo);
              curY += il.shownBodyH;
            }

            if (gl.expFrac > 0.15) {
              double eOp = std::clamp((gl.expFrac - 0.15) / 0.85, 0.0, 1.0);
              if (il.thumb) {
                curY += 8.0;
                drawRoundedThumbnail(cr, il.thumb,
                                     Rect{tx, curY, 64.0, 64.0}, 10.0, eOp);
                curY += 64.0;
              }

              // Clean flat primary text action buttons (real D-Bus actions only)
              if (il.actionRowH > 16.0 && !il.realActions.empty()) {
                double actH = std::max(22.0, il.actionRowH - 6.0);
                double actY = curY + 5.0;
                double actOp =
                    eOp * std::clamp((il.actionRowH - 16.0) / 14.0, 0.0, 1.0);
                double actFontPx = kActionPx;
                double ax = tx;
                for (const auto *act : il.realActions) {
                  int aAid = kAnimNotifActionBase + (actionBtnSlot++ % 200);
                  double tw = ui::measureUiText(cr, act->text,
                                                ap.fontFamily.main, actFontPx,
                                                600)
                                  .x +
                              4.0;
                  double maxAW = std::max(24.0, (tx + textColW) - ax);
                  Rect aR{ax, actY, std::min(tw, maxAW), actH};
                  double aH = vs.hoverAnims.hover(aAid);
                  double aP = vs.hoverAnims.press(aAid);
                  if (aH > 0.01 || aP > 0.01) {
                    Color aBg = stateBg(Color{0, 0, 0, 0},
                                        ap.colors.colPrimary.withAlpha(0.12),
                                        ap.colors.colPrimary.withAlpha(0.20),
                                        aH, aP);
                    lui::drawRoundedRect(cr, aR.x - 6.0, aR.y, aR.w + 12.0,
                                         aR.h, 6.0,
                                         aBg.withAlpha(aBg.a * actOp));
                  }
                  ui::UiTextOptions ao;
                  ao.family = ap.fontFamily.main;
                  ao.sizePx = actFontPx;
                  ao.weight = 600;
                  ao.align = ui::Align::Left;
                  ao.alpha = actOp;
                  ui::drawUiText(cr, act->text, ap.colors.colPrimary, aR, ao);
                  if (gl.expFrac > 0.35) {
                    pushCardHit(SrHitKind::NotifAction, aR, n.id,
                                act->identifier, aAid);
                  }
                  ax += aR.w + 14.0;
                }
              }
            }

            Rect expHitR{expR.x - 4.0, expR.y - 4.0, expR.w + 8.0,
                         expR.h + 8.0};
            pushCardHit(SrHitKind::NotifGroupExpand, expHitR, gIdx,
                        gl.g.appName, expAid);
          }

          cairo_restore(cr); // clip
          if (fadeAlpha < 0.999) {
            cairo_pop_group_to_source(cr);
            cairo_paint_with_alpha(cr, fadeAlpha);
          }
          cairo_restore(cr);
        }
        cy += gl.cardH;
      }
    }
    cairo_restore(cr);
  } else {
    vs.notifMaxScroll = 0.0;
  }

  // Animated PagePlaceholder.qml (MaterialShape.Ghostish + 56px icon + rotation)
  if (emptyFrac > 0.01) {
    double cx = listRect.x + listRect.w * 0.5;
    double cy = listRect.y + listRect.h * 0.5 - 22.0 * (1.0 - emptyFrac);
    double rot = -0.52 * (1.0 - emptyFrac);
    cairo_save(cr);
    if (emptyFrac < 0.999)
      cairo_push_group(cr);
    ui::drawMaterialShape(cr, ui::MaterialShapeKind::Ghostish, cx, cy - 16.0,
                          80.0, ap.colors.colSecondaryContainer, rot);
    ui::drawSymbol(cr, "notifications_active", 56.0,
                   ap.colors.colOnSecondaryContainer, cx, cy - 16.0, 0.0, -1,
                   rot);
    ui::UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.small;
    popts.weight = 450;
    popts.align = ui::Align::Center;
    ui::drawUiText(cr, "Nothing", ap.m3.m3outline,
                   Rect{listRect.x, cy + 30.0, listRect.w, 22.0}, popts);
    if (emptyFrac < 0.999) {
      cairo_pop_group_to_source(cr);
      cairo_paint_with_alpha(cr, emptyFrac);
    }
    cairo_restore(cr);
  }

  // Bottom ButtonGroup: DND | N notifications | Clear (with GroupButton clickBounce!)
  Rect row{area.x + pad, area.y + area.h - pad - statusH, area.w - pad * 2.0,
           statusH};
  bool silent = svc.notifications.silent();
  double dndT = (vs.dndToggledFrac >= 0.0) ? std::clamp(vs.dndToggledFrac, 0.0, 1.0)
                                           : (silent ? 1.0 : 0.0);
  double dndH = vs.hoverAnims.hover(kAnimNotifDnd);
  double dndP = vs.hoverAnims.press(kAnimNotifDnd);
  double dndB = std::clamp(std::max(dndP, vs.dndBounceFrac), 0.0, 1.3);

  double clrH = vs.hoverAnims.hover(kAnimNotifClear);
  double clrP = vs.hoverAnims.press(kAnimNotifClear);
  double clrB = std::clamp(std::max(clrP, vs.clearBounceFrac), 0.0, 1.3);

  double sideWDnd = 46.0 + 8.0 * dndB;
  double sideWClr = 46.0 + 8.0 * clrB;
  double gap = 4.0;
  Rect dndR{row.x, row.y, sideWDnd, statusH};
  Rect clearR{row.x + row.w - sideWClr, row.y, sideWClr, statusH};
  Rect midR{dndR.x + dndR.w + gap, row.y,
            std::max(10.0, clearR.x - (dndR.x + dndR.w) - gap * 2.0), statusH};

  double dndRadL = (statusH * 0.5) * (1.0 - std::min(1.0, dndB)) +
                   11.0 * std::min(1.0, dndB);
  Color dndBg = Color::mix(
      stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
              ap.colors.colPrimaryActive, dndH, dndP),
      stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
              ap.colors.colLayer2Active, dndH, dndP),
      dndT);
  Color dndFg = Color::mix(ap.colors.colOnPrimary, ap.colors.colOnLayer1, dndT);
  ui::drawRoundedRectCorners(cr, dndR.x, dndR.y, dndR.w, dndR.h, dndRadL, 6.0,
                             6.0, dndRadL, dndBg);
  ui::drawSymbol(cr, "notifications_paused", 19.0, dndFg,
                 dndR.x + dndR.w * 0.5, dndR.y + dndR.h * 0.5, dndT, -1,
                 vs.dndWobbleRad);
  pushHit(vs, SrHitKind::NotifDnd, dndR, -1, "", kAnimNotifDnd);

  lui::drawRoundedRect(cr, midR.x, midR.y, midR.w, midR.h, 6.0,
                       ap.colors.colLayer2);
  std::string cntText = std::to_string(notifs.size()) + " notifications";
  ui::UiTextOptions copts;
  copts.family = ap.fontFamily.main;
  copts.sizePx = ap.fontSize.small;
  copts.weight = 450;
  copts.align = ui::Align::Center;
  ui::drawUiText(cr, cntText, ap.colors.colOnLayer1, midR, copts);

  double clrRadR = (statusH * 0.5) * (1.0 - std::min(1.0, clrB)) +
                   11.0 * std::min(1.0, clrB);
  Color clrBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                        ap.colors.colLayer2Active, clrH, clrP);
  ui::drawRoundedRectCorners(cr, clearR.x, clearR.y, clearR.w, clearR.h, 6.0,
                             clrRadR, clrRadR, 6.0, clrBg);
  double sweepDx = std::sin(vs.clearSweepFrac * 3.14159265359) * 5.0;
  double sweepRot = std::sin(vs.clearSweepFrac * 3.14159265359) * 0.28;
  ui::drawSymbol(cr, "delete_sweep", 19.0, ap.colors.colOnLayer1,
                 clearR.x + clearR.w * 0.5 + sweepDx, clearR.y + clearR.h * 0.5,
                 0.0, -1, sweepRot);
  pushHit(vs, SrHitKind::NotifClear, clearR, -1, "", kAnimNotifClear);

  if (opacity < 0.999) {
    cairo_pop_group_to_source(cr);
    cairo_paint_with_alpha(cr, opacity);
  }
  cairo_restore(cr);
}


} // namespace lbar::sr::detail
