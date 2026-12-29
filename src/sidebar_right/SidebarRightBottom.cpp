#include "sidebar_right/SidebarRightRenderInternal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace lbar::sr::detail {

void drawCalendarTab(ltk::Painter &p, const BarServices &svc, const Rect &area,
                     SidebarRightViewState &vs, double effScale) {
  const auto &ap = svc.cfg.appearance();
  std::tm today = svc.state.currentLocalTime();
  int curYear = today.tm_year + 1900;
  int curMonth = today.tm_mon;
  int curDay = today.tm_mday;

  int viewMonthAbs = curYear * 12 + curMonth + vs.calendarMonthShift;
  int vYear = viewMonthAbs / 12;
  int vMonth = viewMonthAbs % 12;
  if (vMonth < 0) {
    vMonth += 12;
    --vYear;
  }

  // Exact CalendarDayButton.qml: 38x38 cells, 5px spacing
  double cell = 38.0;
  double gap = 5.0;
  double gridW = 7.0 * cell + 6.0 * gap; // 296px
  double gx = area.x + (area.w - gridW) * 0.5;
  double gy = area.y + 10.0;

  // Header row
  std::string hdr = (vs.calendarMonthShift != 0 ? "• " : "") +
                    formatMonthYear(vYear, vMonth);
  double hw = ui::measureUiText(&p, hdr, ap.fontFamily.main,
                                ap.fontSize.normal, 500)
                  .x +
              20.0;
  Rect hdrBtn{gx, gy, std::min(hw, gridW - 78.0), 34.0};
  Color hBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimCalReset),
                      vs.hoverAnims.press(kAnimCalReset));
  p.fillRoundedRect(hdrBtn, ltk::CornerRadii(17.0), hBg);
  ui::UiTextOptions hopts;
  hopts.family = ap.fontFamily.main;
  hopts.sizePx = ap.fontSize.normal;
  hopts.weight = 500;
  hopts.align = ui::Align::Center;
  ui::drawUiText(p, hdr, ap.colors.colOnLayer1, hdrBtn, hopts);
  pushHit(vs, SrHitKind::CalReset, hdrBtn, -1, "", kAnimCalReset);

  Rect nextBtn{gx + gridW - 34.0, gy, 34.0, 34.0};
  Rect prevBtn{nextBtn.x - 39.0, gy, 34.0, 34.0};
  Color pBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimCalPrev),
                      vs.hoverAnims.press(kAnimCalPrev));
  Color nBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimCalNext),
                      vs.hoverAnims.press(kAnimCalNext));
  p.fillRoundedRect(prevBtn, ltk::CornerRadii(17.0), pBg);
  ui::drawSymbol(p, "chevron_left", 20.0, ap.colors.colOnLayer1,
                 prevBtn.x + 17.0, prevBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::CalPrev, prevBtn, -1, "", kAnimCalPrev);
  p.fillRoundedRect(nextBtn, ltk::CornerRadii(17.0), nBg);
  ui::drawSymbol(p, "chevron_right", 20.0, ap.colors.colOnLayer1,
                 nextBtn.x + 17.0, nextBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::CalNext, nextBtn, -1, "", kAnimCalNext);

  // 6x7 day matrix + weekday labels cached into an offscreen ltk::Image
  static const char *kWeekDays[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
  double wy = gy + 38.0;
  double rowY = wy + 34.0;
  double availH = std::max(180.0, area.y + area.h - 10.0 - rowY);
  double rowStep = std::min(cell + 5.0, availH / 6.0);
  double drawCellH = std::min(cell, rowStep - 3.0);
  double cacheH = 34.0 + 5.0 * rowStep + drawCellH + 2.0;

  double sx = std::max(1.0, effScale);
  struct CalendarGridCache {
    ltk::Image image;
    int vYear = -1;
    int vMonth = -1;
    int curYear = -1;
    int curMonth = -1;
    int curDay = -1;
    int logW = 0;
    int logH = 0;
    double scale = 0.0;
    double rowStep = 0.0;
    double drawCellH = 0.0;
    double fontSize = 0.0;
    double rounding = 0.0;
    std::string fontFamily;
    uint32_t colOnLayer1 = 0;
    uint32_t colPrimary = 0;
    uint32_t colOnPrimary = 0;
    uint32_t colOutlineVariant = 0;
  };
  static CalendarGridCache sCalCache;

  auto packColor = [](const Color &c) -> uint32_t {
    uint32_t r = static_cast<uint32_t>(std::clamp(c.r, 0.0, 1.0) * 255.0 + 0.5);
    uint32_t g = static_cast<uint32_t>(std::clamp(c.g, 0.0, 1.0) * 255.0 + 0.5);
    uint32_t b = static_cast<uint32_t>(std::clamp(c.b, 0.0, 1.0) * 255.0 + 0.5);
    uint32_t a = static_cast<uint32_t>(std::clamp(c.a, 0.0, 1.0) * 255.0 + 0.5);
    return (a << 24) | (r << 16) | (g << 8) | b;
  };

  int logW = static_cast<int>(std::ceil(gridW));
  int logH = static_cast<int>(std::ceil(cacheH));
  uint32_t cOnLayer1 = packColor(ap.colors.colOnLayer1);
  uint32_t cPrimary = packColor(ap.colors.colPrimary);
  uint32_t cOnPrimary = packColor(ap.m3.m3onPrimary);
  uint32_t cOutline = packColor(ap.colors.colOutlineVariant);

  bool valid = sCalCache.image.valid() && sCalCache.vYear == vYear &&
               sCalCache.vMonth == vMonth && sCalCache.curYear == curYear &&
               sCalCache.curMonth == curMonth && sCalCache.curDay == curDay &&
               sCalCache.logW == logW && sCalCache.logH == logH &&
               std::abs(sCalCache.scale - sx) < 0.001 &&
               std::abs(sCalCache.rowStep - rowStep) < 0.01 &&
               std::abs(sCalCache.drawCellH - drawCellH) < 0.01 &&
               std::abs(sCalCache.fontSize - ap.fontSize.small) < 0.01 &&
               std::abs(sCalCache.rounding - ap.rounding.small) < 0.01 &&
               sCalCache.fontFamily == ap.fontFamily.main &&
               sCalCache.colOnLayer1 == cOnLayer1 &&
               sCalCache.colPrimary == cPrimary &&
               sCalCache.colOnPrimary == cOnPrimary &&
               sCalCache.colOutlineVariant == cOutline;

  if (!valid) {
    ltk::Painter cp = ltk::Painter::createOffscreen(logW, logH, sx);
    if (cp.valid()) {
      cp.clear();

      // Weekday labels
      ui::UiTextOptions wdopts;
      wdopts.family = ap.fontFamily.main;
      wdopts.sizePx = ap.fontSize.small;
      wdopts.weight = 600;
      wdopts.align = ui::Align::Center;
      wdopts.elideRight = false;
      for (int i = 0; i < 7; ++i) {
        ui::drawUiText(cp, kWeekDays[i], ap.colors.colOnLayer1,
                       Rect{i * (cell + gap), 0.0, cell, 30.0}, wdopts);
      }

      // 6x7 day matrix (38x38, 5px horizontal & 5px vertical spacing clamped to fit)
      int firstWday = weekdayMondayZero(vYear, vMonth, 1);
      int dim = daysInMonth(vYear, vMonth);
      int prevM = (vMonth == 0) ? 11 : (vMonth - 1);
      int prevY = (vMonth == 0) ? (vYear - 1) : vYear;
      int prevDim = daysInMonth(prevY, prevM);

      for (int row = 0; row < 6; ++row) {
        for (int col = 0; col < 7; ++col) {
          int idx = row * 7 + col;
          int dayNum = 0;
          int status = 0; // -1 other month, 0 normal, 1 today
          if (idx < firstWday) {
            dayNum = prevDim - firstWday + idx + 1;
            status = -1;
          } else if (idx < firstWday + dim) {
            dayNum = idx - firstWday + 1;
            status = (vYear == curYear && vMonth == curMonth && dayNum == curDay)
                         ? 1
                         : 0;
          } else {
            dayNum = idx - firstWday - dim + 1;
            status = -1;
          }
          Rect dr{col * (cell + gap), 34.0 + row * rowStep, cell, drawCellH};
          if (status == 1) {
            cp.fillRoundedRect(dr, ltk::CornerRadii(ap.rounding.small),
                               ap.colors.colPrimary);
          }
          Color fg = (status == 1) ? ap.m3.m3onPrimary
                                   : (status == 0) ? ap.colors.colOnLayer1
                                                   : ap.colors.colOutlineVariant;
          ui::UiTextOptions dopts;
          dopts.family = ap.fontFamily.main;
          dopts.sizePx = ap.fontSize.small;
          dopts.weight = (status == 1) ? 600 : 450;
          dopts.align = ui::Align::Center;
          dopts.elideRight = false;
          ui::drawUiText(cp, std::to_string(dayNum), fg, dr, dopts);
        }
      }

      sCalCache.image = cp.snapshotImage();
      sCalCache.vYear = vYear;
      sCalCache.vMonth = vMonth;
      sCalCache.curYear = curYear;
      sCalCache.curMonth = curMonth;
      sCalCache.curDay = curDay;
      sCalCache.logW = logW;
      sCalCache.logH = logH;
      sCalCache.scale = sx;
      sCalCache.rowStep = rowStep;
      sCalCache.drawCellH = drawCellH;
      sCalCache.fontSize = ap.fontSize.small;
      sCalCache.rounding = ap.rounding.small;
      sCalCache.fontFamily = ap.fontFamily.main;
      sCalCache.colOnLayer1 = cOnLayer1;
      sCalCache.colPrimary = cPrimary;
      sCalCache.colOnPrimary = cOnPrimary;
      sCalCache.colOutlineVariant = cOutline;
    }
  }

  if (sCalCache.image.valid()) {
    p.drawImage(sCalCache.image,
                Rect{gx, wy, static_cast<double>(logW),
                     static_cast<double>(logH)},
                ltk::ImageFit::Fill, ltk::CornerRadii(0.0));
  }
}

void drawTodoTab(ltk::Painter &p, const BarServices &svc, const Rect &area,
                 SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  Rect tabBarR{area.x, area.y + 8.0, area.w - 10.0, 42.0};
  std::vector<ui::TabBarItem> tabs = {{"checklist", "Unfinished"},
                                      {"check_circle", "Done"}};
  std::vector<double> hovers = {vs.hoverAnims.hover(kAnimTodoTabBase + 0),
                                vs.hoverAnims.hover(kAnimTodoTabBase + 1)};
  double idx1 = (vs.todoTabIdx1 >= 0.0) ? vs.todoTabIdx1
                                        : static_cast<double>(vs.todoTab);
  double idx2 = (vs.todoTabIdx2 >= 0.0) ? vs.todoTabIdx2
                                        : static_cast<double>(vs.todoTab);
  ui::drawSecondaryTabBar(p, ap, tabBarR, tabs, idx1, idx2, vs.todoTab,
                          hovers);
  double tw = tabBarR.w * 0.5;
  pushHit(vs, SrHitKind::TodoTab, Rect{tabBarR.x, tabBarR.y, tw, tabBarR.h}, 0,
          "", kAnimTodoTabBase + 0);
  pushHit(vs, SrHitKind::TodoTab,
          Rect{tabBarR.x + tw, tabBarR.y, tw, tabBarR.h}, 1, "",
          kAnimTodoTabBase + 1);

  Rect listR{area.x, tabBarR.y + tabBarR.h + 10.0, area.w - 10.0,
             std::max(0.0, area.y + area.h - (tabBarR.y + tabBarR.h + 18.0))};
  vs.todoListRect = listR;

  bool wantDone = (vs.todoTab == 1);
  struct FilteredTask {
    const TodoItem *item;
    int origIdx;
    double h;
    double textH;
  };
  std::vector<FilteredTask> tasks;
  const auto &all = svc.todo.items();
  double totalH = 0.0;
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].done != wantDone)
      continue;
    double th = ui::measureUiTextWrapped(all[i].content, ap.fontFamily.main,
                                         ap.fontSize.small, listR.w - 20.0, 450)
                    .y;
    double ch = 8.0 + th + 4.0 + 28.0 + 6.0;
    tasks.push_back({&all[i], static_cast<int>(i), ch, th});
    totalH += ch + 5.0;
  }
  double bottomPad = 70.0;
  vs.todoMaxScroll = std::max(0.0, totalH + bottomPad - listR.h);
  vs.todoScrollY = std::clamp(vs.todoScrollY, 0.0, vs.todoMaxScroll);

  if (tasks.empty()) {
    double cx = listR.x + listR.w * 0.5;
    double cy = listR.y + listR.h * 0.5 - 12.0;
    ui::drawSymbol(p, wantDone ? "checklist" : "check_circle", 52.0,
                   ap.m3.m3outline, cx, cy - 18.0, 0.0);
    ui::UiTextOptions popts;
    popts.family = ap.fontFamily.main;
    popts.sizePx = ap.fontSize.normal;
    popts.weight = 450;
    popts.align = ui::Align::Center;
    ui::drawUiText(p,
                   wantDone ? "Finished tasks will go here" : "Nothing here!",
                   ap.m3.m3outline, Rect{listR.x, cy + 20.0, listR.w, 22.0},
                   popts);
  } else {
    p.save();
    p.clipRect(listR);
    double ty = listR.y - vs.todoScrollY;
    for (size_t idx = 0; idx < tasks.size(); ++idx) {
      const auto &t = tasks[idx];
      Rect crRect{listR.x, ty, listR.w, t.h};
      if (crRect.y + crRect.h >= listR.y && crRect.y <= listR.y + listR.h) {
        p.fillRoundedRect(crRect, ltk::CornerRadii(ap.rounding.small),
                          ap.colors.colLayer2);
        ui::UiTextOptions topts;
        topts.family = ap.fontFamily.main;
        topts.sizePx = ap.fontSize.small;
        topts.weight = 450;
        topts.wrap = true;
        topts.maxLines = 8;
        ui::drawUiText(p, t.item->content, ap.colors.colOnLayer1,
                       Rect{crRect.x + 10.0, crRect.y + 8.0, listR.w - 20.0,
                            t.textH + 4.0},
                       topts);

        Rect delR{crRect.x + crRect.w - 36.0, crRect.y + crRect.h - 32.0, 26.0,
                  26.0};
        Rect doneR{delR.x - 30.0, delR.y, 26.0, 26.0};
        int doneAid = kAnimTodoDoneBase + static_cast<int>(idx % 50);
        int delAid = kAnimTodoDelBase + static_cast<int>(idx % 50);
        double dh = vs.hoverAnims.hover(doneAid);
        double xh = vs.hoverAnims.hover(delAid);
        if (dh > 0.01) {
          p.fillRoundedRect(
              doneR, ltk::CornerRadii(13.0),
              ap.colors.colLayer3Hover.withAlpha(ap.colors.colLayer3Hover.a *
                                                 dh));
        }
        if (xh > 0.01) {
          p.fillRoundedRect(
              delR, ltk::CornerRadii(13.0),
              ap.colors.colLayer3Hover.withAlpha(ap.colors.colLayer3Hover.a *
                                                 xh));
        }
        ui::drawSymbol(p, t.item->done ? "remove_done" : "check", 19.0,
                       ap.colors.colOnLayer1, doneR.x + 13.0, doneR.y + 13.0,
                       0.0);
        ui::drawSymbol(p, "delete_forever", 19.0, ap.colors.colOnLayer1,
                       delR.x + 13.0, delR.y + 13.0, 0.0);
        pushHit(vs, SrHitKind::TodoToggleDone, doneR, t.origIdx, "", doneAid);
        pushHit(vs, SrHitKind::TodoDelete, delR, t.origIdx, "", delAid);
      }
      ty += t.h + 5.0;
    }
    p.restore();
  }

  // FAB (48x48 bottom right)
  double fabH = vs.hoverAnims.hover(kAnimTodoFab);
  double fabP = vs.hoverAnims.press(kAnimTodoFab);
  Rect fabR{area.x + area.w - 14.0 - 48.0, area.y + area.h - 14.0 - 48.0, 48.0,
            48.0};
  p.drawShadow(fabR, ltk::CornerRadii(16.0), ap.colors.colShadow,
               8.0 + fabH * 2.0, 2.0);
  Color fabBg =
      stateBg(ap.colors.colPrimaryContainer, ap.colors.colPrimaryContainerHover,
              ap.colors.colPrimaryContainerActive, fabH, fabP);
  p.fillRoundedRect(fabR, ltk::CornerRadii(16.0 - fabP * 4.0), fabBg);
  ui::drawSymbol(p, "add", 24.0, ap.colors.colOnPrimaryContainer,
                 fabR.x + 24.0, fabR.y + 24.0, 0.0);
  pushHit(vs, SrHitKind::TodoFab, fabR, -1, "", kAnimTodoFab);

  // Add Task modal overlay (animated scrim + M3E spring scale)
  double mfRaw = vs.useLiveAnims
                     ? vs.todoModalFrac
                     : (vs.showTodoAddDialog ? 1.0 : vs.todoModalFrac);
  double mfAlpha = std::clamp(mfRaw, 0.0, 1.0);
  double mfSpatial = std::clamp(mfRaw, 0.0, 1.08);
  if (mfAlpha > 0.01) {
    p.fillRoundedRect(
        area, ltk::CornerRadii(ap.rounding.small),
        ap.colors.colScrim.withAlpha(ap.colors.colScrim.a * mfAlpha));
    double mw = area.w - 32.0;
    double mh = 158.0;
    double sc = 0.94 + 0.06 * mfSpatial;
    Rect dlg{area.x + 16.0, area.y + (area.h - mh) * 0.5, mw, mh};
    p.save();
    p.translate(dlg.x + dlg.w * 0.5, dlg.y + dlg.h * 0.5);
    p.scale(sc, sc);
    p.translate(-(dlg.x + dlg.w * 0.5), -(dlg.y + dlg.h * 0.5));
    p.beginLayer();
    p.fillRoundedRect(dlg, ltk::CornerRadii(ap.rounding.normal),
                      ap.m3.m3surfaceContainerHigh);

    ui::UiTextOptions hOpts;
    hOpts.family = ap.fontFamily.main;
    hOpts.sizePx = ap.fontSize.larger;
    hOpts.weight = 500;
    ui::drawUiText(p, "Add task", ap.m3.m3onSurface,
                   Rect{dlg.x + 16.0, dlg.y + 14.0, dlg.w - 32.0, 24.0}, hOpts);

    Rect inpR{dlg.x + 16.0, dlg.y + 52.0, dlg.w - 32.0, 42.0};
    p.strokeRoundedRect(inpR, ltk::CornerRadii(ap.rounding.verysmall),
                        ap.colors.colPrimary, 2.0);
    std::string txt = vs.todoInput.text();
    ui::UiTextOptions iOpts;
    iOpts.family = ap.fontFamily.main;
    iOpts.sizePx = ap.fontSize.small;
    iOpts.weight = 450;
    ui::drawUiText(p, txt.empty() ? "Task description" : txt,
                   txt.empty() ? ap.m3.m3outline : ap.m3.m3onSurface,
                   Rect{inpR.x + 10.0, inpR.y, inpR.w - 20.0, inpR.h}, iOpts);
    pushHit(vs, SrHitKind::TodoModalInput, inpR);

    Rect addR{dlg.x + dlg.w - 16.0 - 74.0, dlg.y + dlg.h - 16.0 - 34.0, 74.0,
              34.0};
    Rect cancelR{addR.x - 8.0 - 78.0, addR.y, 78.0, 34.0};
    Color canBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer3Hover,
                          ap.colors.colLayer3Active,
                          vs.hoverAnims.hover(kAnimTodoCancel),
                          vs.hoverAnims.press(kAnimTodoCancel));
    if (canBg.a > 0.001)
      p.fillRoundedRect(cancelR, ltk::CornerRadii(17.0), canBg);
    Color addBg = txt.empty()
                      ? ap.colors.colLayer2
                      : stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                                ap.colors.colPrimaryActive,
                                vs.hoverAnims.hover(kAnimTodoAdd),
                                vs.hoverAnims.press(kAnimTodoAdd));
    p.fillRoundedRect(addR, ltk::CornerRadii(17.0), addBg);
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.small;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(p, "Cancel", ap.colors.colPrimary, cancelR, bOpts);
    ui::drawUiText(p, "Add",
                   txt.empty() ? ap.colors.colSubtext : ap.colors.colOnPrimary,
                   addR, bOpts);
    pushHit(vs, SrHitKind::TodoModalCancel, cancelR, -1, "", kAnimTodoCancel);
    pushHit(vs, SrHitKind::TodoModalAdd, addR, -1, "", kAnimTodoAdd);
    p.endLayer(mfAlpha);
    p.restore();
  }
}

void drawTimerTab(ltk::Painter &p, const BarServices &svc, const Rect &area,
                  SidebarRightViewState &vs) {
  const auto &ap = svc.cfg.appearance();
  const auto &tm = svc.timers.state();

  Rect tabBarR{area.x, area.y + 8.0, area.w - 10.0, 42.0};
  std::vector<ui::TabBarItem> tabs = {{"search_activity", "Pomodoro"},
                                      {"timer", "Stopwatch"}};
  std::vector<double> hovers = {vs.hoverAnims.hover(kAnimTimerTabBase + 0),
                                vs.hoverAnims.hover(kAnimTimerTabBase + 1)};
  double idx1 = (vs.timerTabIdx1 >= 0.0) ? vs.timerTabIdx1
                                         : static_cast<double>(vs.timerTab);
  double idx2 = (vs.timerTabIdx2 >= 0.0) ? vs.timerTabIdx2
                                         : static_cast<double>(vs.timerTab);
  ui::drawSecondaryTabBar(p, ap, tabBarR, tabs, idx1, idx2, vs.timerTab,
                          hovers);
  double tw = tabBarR.w * 0.5;
  pushHit(vs, SrHitKind::TimerTab, Rect{tabBarR.x, tabBarR.y, tw, tabBarR.h}, 0,
          "", kAnimTimerTabBase + 0);
  pushHit(vs, SrHitKind::TimerTab,
          Rect{tabBarR.x + tw, tabBarR.y, tw, tabBarR.h}, 1, "",
          kAnimTimerTabBase + 1);

  Rect body{area.x, tabBarR.y + tabBarR.h + 12.0, area.w - 10.0,
            std::max(0.0, area.y + area.h - (tabBarR.y + tabBarR.h + 16.0))};
  double cx = body.x + body.w * 0.5;

  if (vs.timerTab == 0) {
    double circleSz = std::min(196.0, body.h - 60.0);
    double cy = body.y + circleSz * 0.5 + 8.0;
    double dur = std::max(1, tm.pomodoroLapDuration());
    double frac = std::clamp(tm.pomodoroSecondsLeft / dur, 0.0, 1.0);
    ui::drawCircularProgress(p, cx, cy, circleSz, 8.0, frac,
                             ap.colors.colPrimary,
                             ap.colors.colSecondaryContainer);

    ui::UiTextOptions timeOpts;
    timeOpts.family = ap.fontFamily.numbers;
    timeOpts.sizePx = 40.0;
    timeOpts.weight = 450;
    timeOpts.width = 0;
    timeOpts.align = ui::Align::Center;
    timeOpts.elideRight = false;
    ui::drawUiText(p, formatMmSs(tm.pomodoroSecondsLeft), ap.m3.m3onSurface,
                   Rect{cx - 80.0, cy - 32.0, 160.0, 44.0}, timeOpts);

    const char *phase = tm.pomodoroLongBreak ? "Long break"
                        : tm.pomodoroBreak   ? "Break"
                                             : "Focus";
    ui::UiTextOptions phOpts;
    phOpts.family = ap.fontFamily.main;
    phOpts.sizePx = ap.fontSize.normal;
    phOpts.weight = 450;
    phOpts.align = ui::Align::Center;
    ui::drawUiText(p, phase, ap.colors.colSubtext,
                   Rect{cx - 70.0, cy + 12.0, 140.0, 22.0}, phOpts);

    Rect badgeR{cx + circleSz * 0.5 - 38.0, cy + circleSz * 0.5 - 38.0, 36.0,
                36.0};
    p.fillRoundedRect(badgeR, ltk::CornerRadii(18.0), ap.colors.colLayer2);
    ui::UiTextOptions cyOpts;
    cyOpts.family = ap.fontFamily.main;
    cyOpts.sizePx = ap.fontSize.normal;
    cyOpts.weight = 500;
    cyOpts.align = ui::Align::Center;
    ui::drawUiText(p, std::to_string(tm.pomodoroCycle + 1),
                   ap.colors.colOnLayer2, badgeR, cyOpts);

    double btnW = 90.0, btnH = 35.0;
    double by = body.y + body.h - btnH - 8.0;
    Rect startR{cx - btnW - 5.0, by, btnW, btnH};
    Rect resetR{cx + 5.0, by, btnW, btnH};

    bool running = tm.pomodoroRunning;
    std::string startLbl =
        running ? "Pause"
                : (tm.pomodoroSecondsLeft == tm.focusTime ? "Start" : "Resume");
    Color sBg =
        running ? stateBg(ap.colors.colSecondaryContainer,
                          ap.colors.colSecondaryContainerHover,
                          ap.colors.colSecondaryContainerActive,
                          vs.hoverAnims.hover(kAnimPomoStart),
                          vs.hoverAnims.press(kAnimPomoStart))
                : stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                          ap.colors.colPrimaryActive,
                          vs.hoverAnims.hover(kAnimPomoStart),
                          vs.hoverAnims.press(kAnimPomoStart));
    p.fillRoundedRect(startR, ltk::CornerRadii(btnH * 0.5), sBg);
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.normal;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(p, startLbl,
                   running ? ap.colors.colOnSecondaryContainer
                           : ap.colors.colOnPrimary,
                   startR, bOpts);
    pushHit(vs, SrHitKind::PomodoroToggle, startR, -1, "", kAnimPomoStart);

    bool canReset = (tm.pomodoroSecondsLeft < dur) || tm.pomodoroCycle > 0 ||
                    tm.pomodoroBreak;
    Color rBg = stateBg(ap.colors.colErrorContainer,
                        ap.colors.colErrorContainerHover,
                        ap.colors.colErrorContainerActive,
                        vs.hoverAnims.hover(kAnimPomoReset),
                        vs.hoverAnims.press(kAnimPomoReset));
    p.fillRoundedRect(resetR, ltk::CornerRadii(btnH * 0.5),
                      rBg.withAlpha(canReset ? 1.0 : 0.45));
    ui::drawUiText(p, "Reset",
                   ap.colors.colOnErrorContainer.withAlpha(canReset ? 1.0
                                                                    : 0.45),
                   resetR, bOpts);
    pushHit(vs, SrHitKind::PomodoroReset, resetR, -1, "", kAnimPomoReset);
  } else {
    bool hasLaps = !tm.stopwatchLaps.empty();
    double btnW = 90.0, btnH = 35.0;
    double by = body.y + body.h - btnH - 8.0;
    double elapsedY =
        hasLaps ? (body.y + 8.0) : (body.y + (body.h - btnH) * 0.5 - 30.0);

    std::string mainTime = formatStopwatchMmSs(tm.stopwatchTime);
    std::string subCs = formatCentis(tm.stopwatchTime);
    double mw = ui::measureUiText(&p, mainTime, ap.fontFamily.numbers, 40.0,
                                  450, 0)
                    .x;
    double cw = ui::measureUiText(&p, ":" + subCs, ap.fontFamily.numbers, 26.0,
                                  450, 0)
                    .x;
    double startX = cx - (mw + cw) * 0.5;
    ui::UiTextOptions tOpts;
    tOpts.family = ap.fontFamily.numbers;
    tOpts.sizePx = 40.0;
    tOpts.weight = 450;
    tOpts.width = 0;
    tOpts.elideRight = false;
    ui::drawUiText(p, mainTime, ap.m3.m3onSurface,
                   Rect{startX, elapsedY, mw + 4.0, 48.0}, tOpts);
    tOpts.sizePx = 24.0;
    ui::drawUiText(p, ":" + subCs, ap.colors.colSubtext,
                   Rect{startX + mw + 2.0, elapsedY + 12.0, cw + 4.0, 34.0},
                   tOpts);

    if (hasLaps) {
      Rect lapR{body.x + 8.0, elapsedY + 56.0, body.w - 16.0,
                std::max(0.0, by - (elapsedY + 68.0))};
      vs.lapListRect = lapR;
      double totalH = tm.stopwatchLaps.size() * 34.0;
      vs.lapMaxScroll = std::max(0.0, totalH - lapR.h);
      vs.lapScrollY = std::clamp(vs.lapScrollY, 0.0, vs.lapMaxScroll);
      p.save();
      p.clipRect(lapR);
      double ly = lapR.y - vs.lapScrollY;
      for (int i = static_cast<int>(tm.stopwatchLaps.size()) - 1; i >= 0;
           --i) {
        int64_t val = tm.stopwatchLaps[i];
        int64_t prev = (i > 0) ? tm.stopwatchLaps[i - 1] : 0;
        Rect row{lapR.x, ly, lapR.w, 30.0};
        p.fillRoundedRect(row, ltk::CornerRadii(ap.rounding.small),
                          ap.colors.colLayer2);
        ui::UiTextOptions lopts;
        lopts.family = ap.fontFamily.numbers;
        lopts.sizePx = ap.fontSize.small;
        lopts.weight = 450;
        lopts.width = 0;
        ui::drawUiText(p, std::to_string(i + 1) + ".", ap.colors.colSubtext,
                       Rect{row.x + 10.0, row.y, 30.0, row.h}, lopts);
        ui::drawUiText(p, formatStopwatchMmSs(val) + "." + formatCentis(val),
                       ap.colors.colOnLayer1,
                       Rect{row.x + 42.0, row.y, 110.0, row.h}, lopts);
        lopts.sizePx = ap.fontSize.smaller;
        lopts.align = ui::Align::Right;
        ui::drawUiText(p, formatLapDelta(val - prev), ap.colors.colPrimary,
                       Rect{row.x + row.w - 92.0, row.y, 82.0, row.h}, lopts);
        ly += 34.0;
      }
      p.restore();
    }

    Rect startR{cx - btnW - 4.0, by, btnW, btnH};
    Rect secR{cx + 4.0, by, btnW, btnH};
    bool running = tm.stopwatchRunning;
    std::string startLbl =
        running ? "Pause" : (tm.stopwatchTime == 0 ? "Start" : "Resume");
    Color sBg =
        running ? stateBg(ap.colors.colSecondaryContainer,
                          ap.colors.colSecondaryContainerHover,
                          ap.colors.colSecondaryContainerActive,
                          vs.hoverAnims.hover(kAnimSwStart),
                          vs.hoverAnims.press(kAnimSwStart))
                : stateBg(ap.colors.colPrimary, ap.colors.colPrimaryHover,
                          ap.colors.colPrimaryActive,
                          vs.hoverAnims.hover(kAnimSwStart),
                          vs.hoverAnims.press(kAnimSwStart));
    p.fillRoundedRect(startR, ltk::CornerRadii(btnH * 0.5), sBg);
    ui::UiTextOptions bOpts;
    bOpts.family = ap.fontFamily.main;
    bOpts.sizePx = ap.fontSize.normal;
    bOpts.weight = 500;
    bOpts.align = ui::Align::Center;
    ui::drawUiText(p, startLbl,
                   running ? ap.colors.colOnSecondaryContainer
                           : ap.colors.colOnPrimary,
                   startR, bOpts);
    pushHit(vs, SrHitKind::StopwatchToggle, startR, -1, "", kAnimSwStart);

    bool canSec = tm.stopwatchTime > 0 || !tm.stopwatchLaps.empty();
    Color secBg = running ? stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                                    ap.colors.colLayer2Active,
                                    vs.hoverAnims.hover(kAnimSwSec),
                                    vs.hoverAnims.press(kAnimSwSec))
                          : stateBg(ap.colors.colErrorContainer,
                                    ap.colors.colErrorContainerHover,
                                    ap.colors.colErrorContainerActive,
                                    vs.hoverAnims.hover(kAnimSwSec),
                                    vs.hoverAnims.press(kAnimSwSec));
    Color secFg =
        running ? ap.colors.colOnLayer2 : ap.colors.colOnErrorContainer;
    p.fillRoundedRect(secR, ltk::CornerRadii(btnH * 0.5),
                      secBg.withAlpha(canSec || running ? 1.0 : 0.45));
    ui::drawUiText(p, running ? "Lap" : "Reset",
                   secFg.withAlpha(canSec || running ? 1.0 : 0.45), secR,
                   bOpts);
    pushHit(vs, SrHitKind::StopwatchSecondary, secR, -1, "", kAnimSwSec);
  }
}

void drawBottomWidgetGroup(ltk::Painter &p, const BarServices &svc,
                           const Rect &area, SidebarRightViewState &vs,
                           double effScale) {
  const auto &ap = svc.cfg.appearance();
  vs.bottomCardRect = area;

  p.save();
  p.fillRoundedRect(area, ltk::CornerRadii(ap.rounding.normal),
                    ap.colors.colLayer1);
  p.clipRoundedRect(area, ltk::CornerRadii(ap.rounding.normal));

  if (area.h < 90.0) {
    // Collapsed bar (smoothly visible when animating toward 54px)
    double alpha = std::clamp((90.0 - area.h) / 36.0, 0.0, 1.0);
    if (vs.bottomCollapsed)
      alpha = std::max(alpha, 0.9);
    Rect expBtn{area.x + 10.0, area.y + (area.h - 34.0) * 0.5, 34.0, 34.0};
    Color ebBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                         ap.colors.colLayer2Active,
                         vs.hoverAnims.hover(kAnimBottomCollapse),
                         vs.hoverAnims.press(kAnimBottomCollapse));
    p.fillRoundedRect(expBtn, ltk::CornerRadii(17.0),
                      ebBg.withAlpha(ebBg.a * alpha));
    ui::drawSymbol(p, "keyboard_arrow_up", 20.0,
                   ap.colors.colOnLayer1.withAlpha(alpha), expBtn.x + 17.0,
                   expBtn.y + 17.0, 0.0);
    pushHit(vs, SrHitKind::BottomCollapse, expBtn, -1, "", kAnimBottomCollapse);

    std::tm tm = svc.state.currentLocalTime();
    std::string dateStr =
        formatTimeFromQtPattern(tm, svc.cfg.config().dateFormat);
    std::string txt = dateStr + "   •   " +
                      std::to_string(svc.todo.unfinishedCount()) + " tasks";
    ui::UiTextOptions topts;
    topts.family = ap.fontFamily.main;
    topts.sizePx = ap.fontSize.large;
    topts.weight = 450;
    topts.alpha = alpha;
    ui::drawUiText(p, txt, ap.colors.colOnLayer1,
                   Rect{expBtn.x + 48.0, area.y, area.w - 68.0, area.h}, topts);
    p.restore();
    return;
  }

  // Exact NavigationRailButton.qml geometry (baseSize=56, baseHighlightHeight=32)
  // Match BottomWidgetGroup.qml leftMargin (10 + 5 ≈ 14) so "Calendar" has breathing room
  double railX = area.x + 14.0;
  double railW = 56.0;

  Rect colBtn{railX + 11.0, area.y + 10.0, 34.0, 34.0};
  Color cBg = stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                      ap.colors.colLayer2Active,
                      vs.hoverAnims.hover(kAnimBottomCollapse),
                      vs.hoverAnims.press(kAnimBottomCollapse));
  p.fillRoundedRect(colBtn, ltk::CornerRadii(17.0), cBg);
  ui::drawSymbol(p, "keyboard_arrow_down", 20.0, ap.colors.colOnLayer1,
                 colBtn.x + 17.0, colBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::BottomCollapse, colBtn, -1, "", kAnimBottomCollapse);

  Rect fullBtn{railX + 11.0, area.y + 50.0, 34.0, 34.0};
  Color fBg = vs.bottomExpanded
                  ? stateBg(ap.colors.colSecondaryContainer,
                            ap.colors.colSecondaryContainerHover,
                            ap.colors.colSecondaryContainerActive,
                            vs.hoverAnims.hover(kAnimBottomExpand),
                            vs.hoverAnims.press(kAnimBottomExpand))
                  : stateBg(ap.colors.colLayer2, ap.colors.colLayer2Hover,
                            ap.colors.colLayer2Active,
                            vs.hoverAnims.hover(kAnimBottomExpand),
                            vs.hoverAnims.press(kAnimBottomExpand));
  p.fillRoundedRect(fullBtn, ltk::CornerRadii(17.0), fBg);
  ui::drawSymbol(p, vs.bottomExpanded ? "close_fullscreen" : "open_in_full",
                 16.0,
                 vs.bottomExpanded ? ap.colors.colOnSecondaryContainer
                                   : ap.colors.colOnLayer1,
                 fullBtn.x + 17.0, fullBtn.y + 17.0, 0.0);
  pushHit(vs, SrHitKind::BottomExpand, fullBtn, -1, "", kAnimBottomExpand);

  // Exact labels & pixelSize=14 from BottomWidgetGroup.qml + NavigationRailButton.qml
  struct RailTab {
    const char *icon;
    const char *name;
  };
  const RailTab railTabs[3] = {
      {"calendar_month", "Calendar"},
      {"done_outline", "To Do"},
      {"schedule", "Timer"},
  };
  double itemH = 56.0;
  double pillH = 32.0;
  double totalRailH = 3.0 * itemH;
  double railStartY =
      std::max(area.y + 92.0, area.y + (area.h - totalRailH) * 0.5 + 18.0);

  // Sliding active indicator pill (NavigationRailTabArray.qml)
  double railIdx = (vs.railIndicatorIdx >= 0.0)
                       ? vs.railIndicatorIdx
                       : static_cast<double>(vs.bottomTab);
  double indY = railStartY + railIdx * itemH + 4.0;
  p.fillRoundedRect(Rect{railX, indY, railW, pillH},
                    ltk::CornerRadii(pillH * 0.5),
                    ap.colors.colSecondaryContainer);

  for (int i = 0; i < 3; ++i) {
    bool active = (vs.bottomTab == i);
    int aid = kAnimRailBase + i;
    double hov = vs.hoverAnims.hover(aid);
    double press = vs.hoverAnims.press(aid);
    Rect tr{railX, railStartY + i * itemH, railW, itemH};
    Rect pillR{railX, tr.y + 4.0, railW, pillH};
    if (!active && hov > 0.01) {
      Color hBg = stateBg(Color{0, 0, 0, 0}, ap.colors.colLayer1Hover,
                          ap.colors.colLayer1Active, hov, press);
      p.fillRoundedRect(pillR, ltk::CornerRadii(pillH * 0.5), hBg);
    }
    ui::drawSymbol(p, railTabs[i].icon, 24.0,
                   active ? ap.m3.m3onSecondaryContainer
                          : ap.colors.colOnLayer1,
                   pillR.x + pillR.w * 0.5, pillR.y + pillR.h * 0.5,
                   active ? 1.0 : 0.0,
                   (active || hov > 0.5) ? 550 : 380);
    ui::UiTextOptions lopts;
    lopts.family = ap.fontFamily.main;
    lopts.sizePx = 14.0;
    lopts.weight = 450;
    lopts.align = ui::Align::Center;
    lopts.elideRight = false;
    ui::drawUiText(p, railTabs[i].name, ap.colors.colOnLayer1,
                   Rect{tr.x - 6.0, pillR.y + pillR.h + 2.0, tr.w + 12.0, 18.0},
                   lopts);
    pushHit(vs, SrHitKind::BottomRailTab, tr, i, "", aid);
  }

  // Right content area (with TabSwitchAnim slide + fade)
  Rect content{area.x + 78.0, area.y, area.w - 78.0, area.h};
  p.save();
  if (std::abs(vs.bottomTabSlideY) > 0.1)
    p.translate(0.0, vs.bottomTabSlideY);
  bool useGroup = (vs.bottomTabFade < 0.999);
  if (useGroup)
    p.beginLayer();
  if (vs.bottomTab == 0)
    drawCalendarTab(p, svc, content, vs, effScale);
  else if (vs.bottomTab == 1)
    drawTodoTab(p, svc, content, vs);
  else
    drawTimerTab(p, svc, content, vs);
  if (useGroup)
    p.endLayer(std::clamp(vs.bottomTabFade, 0.0, 1.0));
  p.restore();

  p.restore();
}


} // namespace lbar::sr::detail
