// Comp Suite — REAPER TCP/MCP embedded layout
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The control set changes with the selected compressor model, just like the
// plug-in's main panel: global options, the model's own controls, then output.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "params.hpp"

namespace comp {
namespace embed {

enum class Kind { Knob, Pill, Fader };
constexpr double kListThreshold = 140.0;

struct Cell {
  Kind kind = Kind::Knob;
  uint32_t param = 0;
  const char* label = "";
  double x = 0.0, y = 0.0, w = 0.0, h = 0.0;
};
struct Section { const char* title = ""; double x = 0.0, y = 0.0, w = 0.0, h = 0.0; };
struct Rect { double x = 0.0, y = 0.0, w = 0.0, h = 0.0; };
struct Layout {
  double width = 0.0, height = 0.0;
  double pad = 0.0, headY = 0.0, headH = 0.0, innerX = 0.0, innerW = 0.0;
  double boxX = 0.0, boxW = 0.0, secHeadH = 0.0, pillH = 0.0, rowGap = 0.0;
  double boxPad = 0.0, knobH = 0.0, faderH = 0.0;
  bool listMode = false;
  int model = 0;
  Rect powerRect, busRect, meterRect;
  std::vector<Cell> cells;
  std::vector<Section> sections;
};

inline double clampd(double v, double lo, double hi) {
  return std::max(lo, std::min(v, hi));
}
inline bool hasBus() { return false; }

struct RowItem { Kind kind; uint32_t param; const char* label; };

struct Plan {
  const char* title = "";
  std::vector<RowItem> knobs;
  std::vector<RowItem> pills;
};

inline Plan makePlan(int model) {
  Plan p;
  const int m = std::clamp(model, 0, 9);
  p.title = kModelLabels[m];
  auto K = [&](uint32_t id, const char* label) {
    p.knobs.push_back({Kind::Knob, id, label});
  };
  auto T = [&](uint32_t id, const char* label) {
    p.pills.push_back({Kind::Pill, id, label});
  };
  switch (m) {
    case 0:
    case 1:  // 76Blue / 76Black
      K(P_INPUT, "INPUT"); K(P_ATTACK, "ATTACK"); K(P_RELEASE, "RELEASE");
      K(P_RATIO, "RATIO"); K(P_MAKEUP, "MAKE UP"); K(P_MIX, "MIX");
      break;
    case 2:  // 2A
      K(P_THRESHOLD, "PEAK RED"); K(P_RATIO, "MODE"); K(P_MAKEUP, "GAIN");
      K(P_MIX, "MIX");
      break;
    case 3:  // 3A
      K(P_THRESHOLD, "PEAK RED"); K(P_MAKEUP, "GAIN"); K(P_MIX, "MIX");
      break;
    case 4:  // Xpress
      K(P_INPUT, "INPUT"); K(P_ATTACK, "ATTACK"); K(P_RELEASE, "RELEASE");
      K(P_RATIO, "RATIO"); K(P_SC_HPF, "SC HPF"); K(P_MIX, "MIX");
      T(P_DISTORTION, "");
      break;
    case 5:  // VCA
      K(P_THRESHOLD, "THRESH"); K(P_RATIO, "RATIO"); K(P_MAKEUP, "MAKE UP");
      K(P_ATTACK, "ATTACK"); K(P_RELEASE, "RELEASE"); K(P_VCA_LINK, "LINK");
      K(P_SC_HPF, "SC HPF"); K(P_MIX, "MIX");
      T(P_VCA_AUTO, "AUTO REL");
      break;
    case 6:  // Clean
      K(P_THRESHOLD, "THRESH"); K(P_RATIO, "RATIO"); K(P_MAKEUP, "MAKE UP");
      K(P_KNEE, "KNEE"); K(P_ATTACK, "ATTACK"); K(P_RELEASE, "RELEASE");
      K(P_INPUT, "INPUT"); K(P_SC_HPF, "SC HPF"); K(P_MIX, "MIX");
      T(P_DISTORTION, "");
      break;
    case 7:  // Molot
      K(P_THRESHOLD, "THRESH"); K(P_RATIO, "RATIO"); K(P_MAKEUP, "MAKE UP");
      K(P_KNEE, "KNEE"); K(P_ATTACK, "ATTACK"); K(P_RELEASE, "RELEASE");
      K(P_INPUT, "INPUT"); K(P_SAT_DRIVE, "SAT DRIVE"); K(P_SC_HPF, "SC HPF");
      K(P_MIX, "DRY/WET");
      T(P_DISTORTION, ""); T(P_ATTACK_MODE, ""); T(P_STEREO_MODE, "");
      break;
    case 8:  // Red
      K(P_THRESHOLD, "THRESH"); K(P_RATIO, "RATIO"); K(P_MAKEUP, "MAKE UP");
      K(P_KNEE, "KNEE"); K(P_ATTACK, "ATTACK"); K(P_RELEASE, "RELEASE");
      K(P_INPUT, "INPUT"); K(P_SC_HPF, "SC HPF");
      T(P_VCA_AUTO, "AUTO REL");
      break;
    default:  // Easy
      K(P_THRESHOLD, "THRESH"); K(P_BEEF, "BEEF"); K(P_AIR, "AIR");
      K(P_SAT_DRIVE, "SAT DRIVE"); K(P_DRUM_TYPE, "DRUM TYPE");
      K(P_SAT_TYPE, "SAT TYPE"); K(P_INPUT, "INPUT"); K(P_SC_HPF, "SC HPF");
      K(P_MIX, "MIX");
      T(P_EASY_MODE, ""); T(P_EASY_CHAR, "");
      break;
  }
  return p;
}

inline void fillHeader(Layout& L, double W, double H) {
  L.width = W;
  L.pad = clampd(W * 0.035, 3.0, 9.0);
  L.innerX = L.pad;
  L.innerW = std::max(10.0, W - 2.0 * L.pad - 9.0);
  L.headY = L.pad * 0.6;
  L.headH = clampd(H * 0.040, 22.0, 30.0);
  L.powerRect = {L.innerX, L.headY, L.headH, L.headH};
}

inline void addKnobRow(Layout& L, double cx, double cellW, double& ry,
                       double rowH, double rowGap,
                       std::initializer_list<RowItem> items) {
  int idx = 0;
  for (const RowItem& it : items) {
    const double cellX = cx + idx * cellW;
    if (it.kind == Kind::Pill) {
      const double ph = clampd(rowH * 0.42, 16.0, 24.0);
      const double pw = std::min(cellW * 0.88, 72.0);
      const double px = cellX + (cellW - pw) * 0.5;
      const double py = ry + (rowH - ph) * 0.5 - std::min(4.0, rowH * 0.08);
      L.cells.push_back({Kind::Pill, it.param, it.label, px, py, pw, ph});
    } else {
      L.cells.push_back({Kind::Knob, it.param, it.label, cellX, ry, cellW, rowH});
    }
    ++idx;
  }
  ry += rowH + rowGap;
}

inline void addStrip(Layout& L, double cx, double cw, double W, double& ry,
                     double pillH, double rowGap,
                     std::initializer_list<RowItem> items) {
  const int n = static_cast<int>(items.size());
  const double gap = clampd(W * 0.008, 1.0, 2.0);
  const double pw = (cw - gap * (n - 1)) / n;
  int idx = 0;
  for (const RowItem& it : items) {
    L.cells.push_back({Kind::Pill, it.param, it.label,
                       cx + idx * (pw + gap), ry, pw, pillH});
    ++idx;
  }
  ry += pillH + rowGap;
}

inline void addGlobalRows(Layout& L, double cx, double cw, double W, double& ry,
                          double pillH, double rowGap, double knobH,
                          double cellW) {
  addStrip(L, cx, cw, W, ry, pillH, rowGap, {{Kind::Pill, P_MODEL, ""}});
  addStrip(L, cx, cw, W, ry, pillH, rowGap,
           {{Kind::Pill, P_AUTO_MAKEUP, "AUTO"},
            {Kind::Pill, P_TRUE_PEAK, "TRUE PK"}});
  addStrip(L, cx, cw, W, ry, pillH, rowGap,
           {{Kind::Pill, P_SC_SOURCE, ""},
            {Kind::Pill, P_LIMITER_ON, "LIMITER"}});
  addStrip(L, cx, cw, W, ry, pillH, rowGap,
           {{Kind::Pill, P_MS_MODE, ""},
            {Kind::Pill, P_OVERSAMPLE, ""}});
  (void)knobH;
  (void)cellW;
}

inline Layout buildGridLayout(double W, double viewH, int model) {
  Layout L;
  fillHeader(L, W, viewH);
  L.listMode = false;
  L.model = model;
  const Plan plan = makePlan(model);
  const int modelKnobs = static_cast<int>(plan.knobs.size());
  const int modelPills = static_cast<int>(plan.pills.size());
  const int mKnobRows = (modelKnobs + 2) / 3;
  const int mPillRows = (modelPills + 2) / 3;
  const int strips = 4 + mPillRows;
  const int knobRows = mKnobRows + 1;
  const int sections = 3;
  const int rows = strips + knobRows + 1;
  const int gaps = rows - sections;
  const double secHeadH = clampd(W * 0.075, 11.0, 16.0);
  const double rowGap = clampd(W * 0.012, 1.0, 2.5);
  const double boxPad = clampd(W * 0.02, 1.0, 3.0);
  const double sectionGap = clampd(W * 0.02, 2.0, 4.0);
  const double desiredKnob = clampd(W * 0.21, 26.0, 40.0);
  const double bodyTop0 = L.headY + L.headH + L.pad * 0.5;
  const double natural =
      bodyTop0 + strips * 18.0 + sections * secHeadH +
      (sections - 1) * sectionGap + 2 * sections * boxPad + gaps * rowGap +
      knobRows * desiredKnob + clampd(W * 0.65, 80.0, 150.0) + L.pad;
  const double H = std::max(viewH, natural);
  L.height = H;
  const double bodyTop = L.headY + L.headH + L.pad * 0.5;
  const double bodyH = std::max(20.0, H - L.pad - bodyTop);
  L.secHeadH = secHeadH;
  L.pillH = clampd(H * 0.026, 14.0, 20.0);
  L.rowGap = rowGap;
  L.boxPad = boxPad;
  L.boxX = L.innerX;
  L.boxW = L.innerW;
  const double fixed = strips * L.pillH + sections * secHeadH +
                       (sections - 1) * sectionGap + 2 * sections * boxPad +
                       gaps * rowGap;
  const double minFader = clampd(H * 0.10, 60.0, 130.0);
  double knobH = (bodyH - fixed - minFader) / std::max(1, knobRows);
  const double minKnob = std::max(12.0, L.pillH * 0.8);
  if (knobH < minKnob) knobH = minKnob;
  if (knobH > 64.0) knobH = 64.0;
  double faderH = bodyH - fixed - knobRows * knobH;
  if (faderH < 24.0) {
    const double available = bodyH - fixed;
    const double shrunk = (available - 24.0) / std::max(1, knobRows);
    if (shrunk < knobH) knobH = std::max(6.0, shrunk);
    faderH = bodyH - fixed - knobRows * knobH;
    if (faderH < 10.0) faderH = 10.0;
  }
  L.knobH = knobH;
  L.faderH = faderH;

  const double cx = L.boxX + L.boxPad;
  const double cw = L.boxW - 2.0 * L.boxPad;
  const double cellW = cw / 3.0;
  double y = bodyTop;
  auto section = [&](const char* title, double height) {
    Section s;
    s.title = title;
    s.x = L.boxX;
    s.y = y;
    s.w = L.boxW;
    s.h = height;
    L.sections.push_back(s);
    const double rowY = y + L.secHeadH + L.boxPad;
    y += height + sectionGap;
    return rowY;
  };

  // GLOBAL
  {
    const double h = L.secHeadH + 2 * L.boxPad + 4 * L.pillH + 3 * L.rowGap;
    double ry = section("GLOBAL", h);
    addGlobalRows(L, cx, cw, W, ry, L.pillH, L.rowGap, L.knobH, cellW);
  }
  // MODEL
  {
    const double h = L.secHeadH + 2 * L.boxPad + mKnobRows * L.knobH +
                     mPillRows * L.pillH +
                     (mKnobRows + mPillRows - 1) * L.rowGap;
    double ry = section(plan.title, h);
    for (int i = 0; i < modelKnobs; i += 3) {
      std::vector<RowItem> items;
      for (int k = i; k < std::min(i + 3, modelKnobs); ++k) {
        items.push_back(plan.knobs[static_cast<size_t>(k)]);
      }
      if (items.size() == 1) {
        addKnobRow(L, cx, cellW, ry, L.knobH, L.rowGap, {items[0]});
      } else if (items.size() == 2) {
        addKnobRow(L, cx, cellW, ry, L.knobH, L.rowGap, {items[0], items[1]});
      } else {
        addKnobRow(L, cx, cellW, ry, L.knobH, L.rowGap,
                   {items[0], items[1], items[2]});
      }
    }
    for (int i = 0; i < modelPills; i += 3) {
      std::vector<RowItem> items;
      for (int k = i; k < std::min(i + 3, modelPills); ++k) {
        items.push_back(plan.pills[static_cast<size_t>(k)]);
      }
      if (items.size() == 1) {
        addStrip(L, cx, cw, W, ry, L.pillH, L.rowGap, {items[0]});
      } else if (items.size() == 2) {
        addStrip(L, cx, cw, W, ry, L.pillH, L.rowGap, {items[0], items[1]});
      } else {
        addStrip(L, cx, cw, W, ry, L.pillH, L.rowGap,
                 {items[0], items[1], items[2]});
      }
    }
  }
  // OUTPUT
  {
    const double h = L.secHeadH + 2 * L.boxPad + L.knobH + L.rowGap + L.faderH;
    double ry = section("OUTPUT", h);
    addKnobRow(L, cx, cellW, ry, L.knobH, L.rowGap,
               {{Kind::Knob, P_LIMITER_THRESH, "LIMIT"}});
    const double faderW = cw * 0.50;
    L.cells.push_back(
        {Kind::Fader, P_OUTPUT, "OUTPUT", cx, ry, faderW, L.faderH});
    const double mg = clampd(W * 0.01, 1.0, 3.0);
    L.meterRect = {cx + faderW + mg, ry, cw - faderW - mg, L.faderH};
  }
  return L;
}

inline Layout buildListLayout(double W, double viewH, int model) {
  Layout L;
  fillHeader(L, W, viewH);
  L.listMode = true;
  L.model = model;
  const Plan plan = makePlan(model);
  const int modelKnobs = static_cast<int>(plan.knobs.size());
  const int modelPills = static_cast<int>(plan.pills.size());
  const int mPillRows = (modelPills + 1) / 2;
  const int strips = 4 + mPillRows;
  const int knobRows = modelKnobs + 1;
  const int sections = 3;
  const int rows = strips + knobRows + 1;
  const int gaps = rows - sections;
  const double pad = L.pad;
  const double boxX = L.innerX;
  const double boxW = L.innerW;
  const double boxPad = clampd(W * 0.02, 1.0, 3.0);
  const double secHeadH = 12.0;
  const double rowGap = clampd(W * 0.015, 1.0, 2.0);
  const double sectionGap = clampd(W * 0.03, 2.0, 4.0);
  const double pillH = clampd(W * 0.24, 18.0, 24.0);
  const double baseRowH = clampd(W * 0.42, 28.0, 40.0);
  const double faderMin = clampd(W * 1.15, 72.0, 120.0);
  const double bodyTop = L.headY + L.headH + pad * 0.5;
  const double fixed = sections * secHeadH + 2 * sections * boxPad +
                       (sections - 1) * sectionGap + gaps * rowGap;
  const double baseNatural = bodyTop + fixed + knobRows * baseRowH +
                             strips * pillH + faderMin + pad;
  const double H = std::max(viewH, baseNatural);
  const double extra = H - baseNatural;
  double rowH = std::min(baseRowH + std::min(extra / std::max(1, knobRows),
                                             std::max(0.0, 46.0 - baseRowH)),
                         46.0);
  const double usedByRows = knobRows * (rowH - baseRowH);
  const double faderH = faderMin + std::max(0.0, extra - usedByRows);
  L.height = H;
  L.boxX = boxX;
  L.boxW = boxW;
  L.secHeadH = secHeadH;
  L.pillH = pillH;
  L.rowGap = rowGap;
  L.boxPad = boxPad;
  L.knobH = rowH;
  L.faderH = faderH;

  const double cx = boxX + boxPad;
  const double cw = boxW - 2.0 * boxPad;
  double y = bodyTop;
  auto section = [&](const char* title, double height) {
    Section s;
    s.title = title;
    s.x = boxX;
    s.y = y;
    s.w = boxW;
    s.h = height;
    L.sections.push_back(s);
    const double rowY = y + secHeadH + boxPad;
    y += height + sectionGap;
    return rowY;
  };
  auto oneKnob = [&](double& ry, uint32_t param, const char* label) {
    addKnobRow(L, cx, cw, ry, rowH, rowGap, {{Kind::Knob, param, label}});
  };
  auto pills2 = [&](double& ry, std::initializer_list<RowItem> items) {
    addStrip(L, cx, cw, W, ry, pillH, rowGap, items);
  };

  // GLOBAL
  {
    double ry = section("GLOBAL", secHeadH + 2 * boxPad + 4 * pillH + 3 * rowGap);
    addGlobalRows(L, cx, cw, W, ry, pillH, rowGap, rowH, cw);
  }
  // MODEL
  {
    const double h = secHeadH + 2 * boxPad + modelKnobs * rowH +
                     mPillRows * pillH + (modelKnobs + mPillRows - 1) * rowGap;
    double ry = section(plan.title, h);
    for (int i = 0; i < modelKnobs; ++i) {
      oneKnob(ry, plan.knobs[static_cast<size_t>(i)].param,
              plan.knobs[static_cast<size_t>(i)].label);
    }
    for (int i = 0; i < modelPills; i += 2) {
      if (i + 1 < modelPills) {
        pills2(ry, {plan.pills[static_cast<size_t>(i)],
                    plan.pills[static_cast<size_t>(i + 1)]});
      } else {
        pills2(ry, {plan.pills[static_cast<size_t>(i)]});
      }
    }
  }
  // OUTPUT
  {
    double ry = section("OUTPUT", secHeadH + 2 * boxPad + rowH + rowGap +
                                      faderH);
    oneKnob(ry, P_LIMITER_THRESH, "LIMIT");
    const double faderW = cw * 0.60;
    L.cells.push_back(
        {Kind::Fader, P_OUTPUT, "OUTPUT", cx, ry, faderW, faderH});
    const double mg = clampd(W * 0.015, 1.0, 3.0);
    L.meterRect = {cx + faderW + mg, ry, cw - faderW - mg, faderH};
  }
  return L;
}

inline Layout buildLayout(double W, double viewH, int model) {
  if (W < kListThreshold) return buildListLayout(W, viewH, model);
  return buildGridLayout(W, viewH, model);
}
inline bool scrollable(const Layout& L, double viewH) {
  return L.height > viewH + 0.5;
}

} // namespace embed
} // namespace comp
