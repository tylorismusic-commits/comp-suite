// Comp Suite — minimal CLAP host smoke test.
// Loads the built bundle, drives audio and parameters, round-trips state,
// and opens the editor on the current X display (run under xvfb-run).
// SPDX-License-Identifier: GPL-3.0-or-later

#include <clap/all.h>

#include <set>
#include <string>

#include "params.hpp"
#include "clap/embedded_layout.hpp"
#include "clap/reaper_embed.hpp"
#include <dlfcn.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/Xatom.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/XShm.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

int gFailures = 0;

void check(bool ok, const char* what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) {
    ++gFailures;
  }
}

constexpr uint32_t kFrames = 512;

struct HostEvents {
  std::vector<clap_event_param_value_t> inputs;
  std::vector<clap_event_param_value_t> outputs;
};

struct FakeBitmap : reaper::IBitmap {
  int w = 0;
  int h = 0;
  std::vector<unsigned int> pixels;
  FakeBitmap(int width, int height)
      : w(width), h(height), pixels(static_cast<size_t>(w) * h, 0u) {}
  unsigned int* getBits() override { return pixels.data(); }
  int getWidth() override { return w; }
  int getHeight() override { return h; }
  int getRowSpan() override { return w; }
  bool resize(int nw, int nh) override {
    w = nw;
    h = nh;
    pixels.assign(static_cast<size_t>(w) * h, 0u);
    return true;
  }
};

uint32_t inSize(const clap_input_events_t* list) {
  return static_cast<uint32_t>(static_cast<HostEvents*>(list->ctx)->inputs.size());
}

const clap_event_header_t* inGet(const clap_input_events_t* list, uint32_t index) {
  return &static_cast<HostEvents*>(list->ctx)->inputs[index].header;
}

bool outTryPush(const clap_output_events_t* list, const clap_event_header_t* hdr) {
  auto* ev = reinterpret_cast<const clap_event_param_value_t*>(hdr);
  static_cast<HostEvents*>(list->ctx)->outputs.push_back(*ev);
  return true;
}

clap_host_t makeHost() {
  clap_host_t host{};
  host.clap_version = CLAP_VERSION;
  host.name = "comp-suite-test";
  host.vendor = "tylorismusic";
  host.version = "1.0";
  return host;
}

int gRescans = 0;
int gCallbacks = 0;
int gLatencyChanges = 0;
int gRestarts = 0;

void hostRescan(const clap_host_t*, clap_param_rescan_flags) { ++gRescans; }
void hostRequestCallback(const clap_host_t*) { ++gCallbacks; }
void hostLatencyChanged(const clap_host_t*) { ++gLatencyChanges; }
void hostRequestRestart(const clap_host_t*) { ++gRestarts; }

const clap_host_params_t kHostParams = {hostRescan, nullptr, nullptr};
const clap_host_latency_t kHostLatency = {hostLatencyChanged};

const void* hostGetExtension(const clap_host_t*, const char* id) {
  if (std::strcmp(id, CLAP_EXT_PARAMS) == 0) {
    return &kHostParams;
  }
  if (std::strcmp(id, CLAP_EXT_LATENCY) == 0) {
    return &kHostLatency;
  }
  return nullptr;
}

const clap_host_t kHost = makeHost();

clap_event_param_value_t paramEvent(uint32_t id, double value) {
  clap_event_param_value_t ev{};
  ev.header.size = sizeof(ev);
  ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
  ev.header.type = CLAP_EVENT_PARAM_VALUE;
  ev.param_id = id;
  ev.note_id = -1;
  ev.port_index = -1;
  ev.channel = -1;
  ev.key = -1;
  ev.value = value;
  return ev;
}

struct MemStream {
  std::vector<unsigned char> data;
  size_t readPos = 0;
};

int64_t streamWrite(const clap_ostream_t* s, const void* buf, uint64_t size) {
  auto* m = static_cast<MemStream*>(s->ctx);
  const auto* bytes = static_cast<const unsigned char*>(buf);
  m->data.insert(m->data.end(), bytes, bytes + size);
  return static_cast<int64_t>(size);
}

int64_t streamRead(const clap_istream_t* s, void* buf, uint64_t size) {
  auto* m = static_cast<MemStream*>(s->ctx);
  const size_t n = std::min<size_t>(size, m->data.size() - m->readPos);
  std::memcpy(buf, m->data.data() + m->readPos, n);
  m->readPos += n;
  return static_cast<int64_t>(n);
}

} // namespace

int main(int argc, char** argv) {
  const char* path = argc > 1 ? argv[1] : "build/clap/CompSuite.clap";
  void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  check(lib != nullptr, "bundle loads");
  if (!lib) {
    std::printf("%s\n", dlerror());
    return 1;
  }
  auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry"));
  check(entry != nullptr, "clap_entry symbol present");
  if (!entry || !entry->init(path)) {
    return 1;
  }

  auto* factory = static_cast<const clap_plugin_factory_t*>(
      entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
  check(factory && factory->get_plugin_count(factory) == 1, "one plugin in factory");

  clap_host_t host = makeHost();
  host.get_extension = hostGetExtension;
  host.request_callback = hostRequestCallback;
  host.request_restart = hostRequestRestart;
  const clap_plugin_t* plugin =
      factory->create_plugin(factory, &host, "com.tylorismusic.compsuite");
  check(plugin != nullptr, "plugin instantiates");
  if (!plugin) {
    return 1;
  }
  check(plugin->init(plugin), "plugin init");

  auto* params = static_cast<const clap_plugin_params_t*>(
      plugin->get_extension(plugin, CLAP_EXT_PARAMS));
  auto* state = static_cast<const clap_plugin_state_t*>(
      plugin->get_extension(plugin, CLAP_EXT_STATE));
  auto* gui = static_cast<const clap_plugin_gui_t*>(
      plugin->get_extension(plugin, CLAP_EXT_GUI));
  auto* meter = static_cast<const clap_plugin_gain_adjustment_metering_t*>(
      plugin->get_extension(plugin, CLAP_EXT_GAIN_ADJUSTMENT_METERING));
  auto* latency = static_cast<const clap_plugin_latency_t*>(
      plugin->get_extension(plugin, CLAP_EXT_LATENCY));
  check(params && params->count(plugin) == comp::P_COUNT,
        "parameter count matches the table");
  check(latency != nullptr, "latency extension present");
  check(latency && latency->get(plugin) == 0,
        "latency is zero with oversampling off");
  check(state != nullptr, "state extension present");
  check(gui != nullptr, "gui extension present");
  check(meter != nullptr, "gain-adjustment metering present");

  clap_param_info_t info{};
  check(params->get_info(plugin, 0, &info) && std::strcmp(info.name, "Model") == 0,
        "parameter 0 is Model");

  check(plugin->activate(plugin, 48000.0, kFrames, kFrames), "activate");
  check(plugin->start_processing(plugin), "start processing");

  // Model-specific controls are hidden from the host's generic list, and a
  // model change announces itself with a parameter-info rescan.
  auto hidden = [&](uint32_t id) {
    clap_param_info_t pi{};
    return params->get_info(plugin, id, &pi) &&
           (pi.flags & CLAP_PARAM_IS_HIDDEN) != 0;
  };

  // Process a loud sine through the 76Blue model with the 'all' ratio, so it
  // reduces gain, and check the output stays finite and bounded.
  HostEvents events;
  events.inputs.push_back(paramEvent(0, 0));   // model 76Blue
  events.inputs.push_back(paramEvent(4, 8.0)); // ratio: ALL (top of the ladder)
  events.inputs.push_back(paramEvent(2, 0.4)); // moderate input drive
  clap_input_events_t inEvents{&events, inSize, inGet};
  clap_output_events_t outEvents{&events, outTryPush};

  std::vector<float> left(kFrames), right(kFrames);
  float* chans[2] = {left.data(), right.data()};
  clap_audio_buffer_t inBuf{};
  inBuf.data32 = chans;
  inBuf.channel_count = 2;
  clap_audio_buffer_t outBuf{};
  outBuf.data32 = chans;
  outBuf.channel_count = 2;

  bool finite = true;
  float peakOut = 0.0f;
  for (int block = 0; block < 200; ++block) {
    for (uint32_t i = 0; i < kFrames; ++i) {
      const double t = (block * kFrames + i) / 48000.0;
      left[i] = right[i] = static_cast<float>(0.5 * std::sin(2.0 * M_PI * 110.0 * t));
    }
    clap_process_t proc{};
    proc.frames_count = kFrames;
    proc.audio_inputs = &inBuf;
    proc.audio_outputs = &outBuf;
    proc.audio_inputs_count = 1;
    proc.audio_outputs_count = 1;
    proc.in_events = &inEvents;
    proc.out_events = &outEvents;
    plugin->process(plugin, &proc);
    for (uint32_t i = 0; i < kFrames; ++i) {
      if (!std::isfinite(left[i]) || !std::isfinite(right[i])) {
        finite = false;
      }
      peakOut = std::max(peakOut, std::fabs(left[i]));
    }
    events.inputs.clear();
  }
  check(finite, "host-driven processing stays finite");
  check(peakOut > 0.02f && peakOut < 4.0f, "processed output has sane level");
  check(meter->get(plugin) < -1.0, "gain-adjustment metering reports reduction");

  double value = 0.0;
  check(params->get_value(plugin, 4, &value) && std::fabs(value - 8.0) < 1e-9,
        "ratio value round-trips through the host");

  // 6:1 is on the shared ladder but not on the 76 button bank: it snaps to
  // the nearest button (4:1), and the host sees the corrected value.
  {
    events.inputs.push_back(paramEvent(4, 4.0));
    clap_input_events_t snapIn{&events, inSize, inGet};
    clap_output_events_t snapOut{&events, outTryPush};
    clap_process_t snapProc{};
    snapProc.frames_count = 0;
    snapProc.audio_inputs = &inBuf;
    snapProc.audio_outputs = &outBuf;
    snapProc.audio_inputs_count = 1;
    snapProc.audio_outputs_count = 1;
    snapProc.in_events = &snapIn;
    snapProc.out_events = &snapOut;
    plugin->process(plugin, &snapProc);
    events.inputs.clear();
    params->get_value(plugin, 4, &value);
    check(std::fabs(value - 3.0) < 1e-9,
          "76 ratio snaps to a button and is reported back");

  // Oversampling changes the reported latency and asks the host for a
  // restart, because CLAP only allows latency to change while activating.
  {
    clap_input_events_t osIn{&events, inSize, inGet};
    clap_output_events_t osOut{&events, outTryPush};
    clap_process_t osProc{};
    osProc.frames_count = 0;
    osProc.audio_inputs = &inBuf;
    osProc.audio_outputs = &outBuf;
    osProc.audio_inputs_count = 1;
    osProc.audio_outputs_count = 1;
    osProc.in_events = &osIn;
    osProc.out_events = &osOut;

    const int restartsBefore = gRestarts;
    events.inputs.push_back(paramEvent(comp::P_OVERSAMPLE, 1.0));
    plugin->process(plugin, &osProc);
    events.inputs.clear();
    check(latency && latency->get(plugin) == 0,
          "old latency is kept until the host reactivates");
    plugin->on_main_thread(plugin);
    check(gRestarts > restartsBefore,
          "oversampling change requests a host restart");

    // The host honours the restart.
    plugin->deactivate(plugin);
    plugin->activate(plugin, 48000.0, kFrames, kFrames);
    check(latency && latency->get(plugin) == 30,
          "2x oversampling reports 30 samples after reactivation");
  const int changesAfter2x = gLatencyChanges;
  plugin->deactivate(plugin);
  plugin->activate(plugin, 48000.0, kFrames, kFrames);
  check(gLatencyChanges == changesAfter2x,
        "reactivation with the same latency does not notify again");

    events.inputs.push_back(paramEvent(comp::P_OVERSAMPLE, 2.0));
    plugin->process(plugin, &osProc);
    events.inputs.clear();
    plugin->on_main_thread(plugin);
    plugin->deactivate(plugin);
    plugin->activate(plugin, 48000.0, kFrames, kFrames);
    check(latency && latency->get(plugin) == 45,
          "4x oversampling reports 45 samples after reactivation");

    events.inputs.push_back(paramEvent(comp::P_OVERSAMPLE, 0.0));
    plugin->process(plugin, &osProc);
    events.inputs.clear();
    plugin->on_main_thread(plugin);
    plugin->deactivate(plugin);
    plugin->activate(plugin, 48000.0, kFrames, kFrames);
    check(latency && latency->get(plugin) == 0,
          "oversampling off reports zero after reactivation");
  }
    // Put ALL back so the state round-trip below still has its reference.
    // The first call clears the dirty flag, the second accepts the event.
    events.inputs.push_back(paramEvent(4, 8.0));
    plugin->process(plugin, &snapProc);
    plugin->process(plugin, &snapProc);
    events.inputs.clear();
  }

  // The sweep started on 76Blue, which has no Easy controls.
  plugin->on_main_thread(plugin);  // dispatch the initial rescan request
  check(hidden(comp::P_BEEF), "Beef hidden on 76Blue");

  // Switch to Clean: the Easy controls disappear from the host list.
  events.inputs.push_back(paramEvent(0, 6.0));  // Clean
  clap_input_events_t modelIn{&events, inSize, inGet};
  clap_output_events_t modelOut{&events, outTryPush};
  clap_process_t modelProc{};
  modelProc.frames_count = 0;
  modelProc.audio_inputs = &inBuf;
  modelProc.audio_outputs = &outBuf;
  modelProc.audio_inputs_count = 1;
  modelProc.audio_outputs_count = 1;
  modelProc.in_events = &modelIn;
  modelProc.out_events = &modelOut;
  const int callbacksBefore = gCallbacks;
  plugin->process(plugin, &modelProc);
  events.inputs.clear();
  check(gCallbacks > callbacksBefore, "model change asks for a main-thread callback");
  const int rescansBefore = gRescans;
  plugin->on_main_thread(plugin);
  check(gRescans > rescansBefore, "main-thread callback rescans parameter info");
  check(hidden(comp::P_BEEF), "Beef hidden on Clean");
  check(hidden(comp::P_AIR), "Air hidden on Clean");
  check(hidden(comp::P_DRUM_TYPE), "Drum Type hidden on Clean");
  check(hidden(comp::P_EASY_MODE), "Character hidden on Clean");
  check(hidden(comp::P_SAT_TYPE), "Saturation Type hidden on Clean");
  check(hidden(comp::P_SAT_DRIVE), "Saturation hidden on Clean");
  check(hidden(comp::P_STEREO_MODE), "Stereo Mode hidden on Clean");
  check(!hidden(comp::P_THRESHOLD), "Threshold still visible on Clean");
  check(!hidden(comp::P_RATIO), "Ratio still visible on Clean");

  // Back to Easy: they return, and nothing else gained a flag.
  events.inputs.push_back(paramEvent(0, 9.0));  // Easy
  plugin->process(plugin, &modelProc);
  events.inputs.clear();
  plugin->on_main_thread(plugin);
  check(!hidden(comp::P_BEEF), "Beef visible again on Easy");
  check(!hidden(comp::P_DRUM_TYPE), "Drum Type visible again on Easy");
  check(!hidden(comp::P_SAT_TYPE), "Saturation Type visible again on Easy");
  check(hidden(comp::P_STEREO_MODE), "Stereo Mode stays hidden on Easy");

  // State round trip: save, change, restore.
  MemStream saved;
  clap_ostream_t out{&saved, streamWrite};
  check(state->save(plugin, &out) && saved.data.size() > 0, "state saves");
  events.inputs.push_back(paramEvent(4, 3.0));
  clap_input_events_t changeEvents{&events, inSize, inGet};
  clap_process_t changeProc{};
  changeProc.frames_count = 0;
  changeProc.in_events = &changeEvents;
  changeProc.out_events = &outEvents;
  changeProc.audio_inputs = &inBuf;
  changeProc.audio_outputs = &outBuf;
  changeProc.audio_inputs_count = 1;
  changeProc.audio_outputs_count = 1;
  plugin->process(plugin, &changeProc);
  events.inputs.clear();
  params->get_value(plugin, 4, &value);
  check(std::fabs(value - 3.0) < 1e-9, "ratio changed to 4:1 before restore");

  MemStream readBack;
  readBack.data = saved.data;
  clap_istream_t in{&readBack, streamRead};
  check(state->load(plugin, &in), "state loads");
  params->get_value(plugin, 4, &value);
  check(std::fabs(value - 8.0) < 1e-9, "state restore brings back ratio");

  // Editor on the current display, if there is one.
  if (gui) {
    Display* probe = XOpenDisplay(nullptr);
    if (probe) {
      XCloseDisplay(probe);
      const bool api = gui->is_api_supported(plugin, CLAP_WINDOW_API_X11, false);
      check(api, "x11 embedding supported");
      check(gui->create(plugin, CLAP_WINDOW_API_X11, false), "gui create");
      Display* dpy = XOpenDisplay(nullptr);
      Window parent = XCreateSimpleWindow(dpy, RootWindow(dpy, DefaultScreen(dpy)), 0, 0,
                                          1040, 640, 0, 0, 0);
      XMapWindow(dpy, parent);
      XFlush(dpy);
      clap_window_t win{};
      win.api = CLAP_WINDOW_API_X11;
      win.x11 = parent;
      check(gui->set_parent(plugin, &win), "gui set_parent");
      // The editor creates its window as a child of `parent`.  Find it and
      // remember where it sits on screen so synthetic events land on it.
      int originX = 0, originY = 0;
      {
        Window rootRet, parentRet, *kids = nullptr;
        unsigned n = 0;
        if (XQueryTree(dpy, parent, &rootRet, &parentRet, &kids, &n) && n > 0) {
          Window child = 0;
          for (unsigned i = 0; i < n; ++i) {
            XWindowAttributes a;
            if (XGetWindowAttributes(dpy, kids[i], &a) && a.width >= 1000) {
              child = kids[i];
            }
          }
          if (child) {
            Window rr;
            int wx, wy;
            XTranslateCoordinates(dpy, child, RootWindow(dpy, DefaultScreen(dpy)),
                                  0, 0, &originX, &originY, &rr);
            unsigned int gw = 0, gh = 0, gb = 0, gd = 0;
            XGetGeometry(dpy, child, &rr, &wx, &wy, &gw, &gh, &gb, &gd);
          }
          XFree(kids);
        }
        std::printf("  editor origin on screen: %d,%d\n", originX, originY);
      }
      check(gui->show(plugin), "gui show");
      std::this_thread::sleep_for(std::chrono::milliseconds(400));
      uint32_t w = 0, h = 0;
      check(gui->get_size(plugin, &w, &h) && w == 1040 && h == 640, "gui size is 1040x640");

      // The panel must actually contain pixels, not just a mapped window.
      {
        Window rootRet, parentRet, *kids = nullptr;
        unsigned n = 0;
        Window child = 0;
        if (XQueryTree(dpy, parent, &rootRet, &parentRet, &kids, &n)) {
          for (unsigned i = 0; i < n; ++i) {
            XWindowAttributes a;
            if (XGetWindowAttributes(dpy, kids[i], &a) && a.width >= 1000) {
              child = kids[i];
            }
          }
          XFree(kids);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        bool painted = false;
        if (child) {
          XImage* img = XGetImage(dpy, child, 0, 0, 200, 120, AllPlanes, ZPixmap);
          if (img) {
            long sum = 0;
            for (int y = 0; y < 120; ++y) {
              for (int x = 0; x < 200; ++x) {
                const unsigned long p = XGetPixel(img, x, y);
                sum += ((p >> 16) & 0xff) + ((p >> 8) & 0xff) + (p & 0xff);
              }
            }
            painted = sum > 0;
            XDestroyImage(img);
          }
        }
        check(painted, "editor window contains rendered pixels");
      }

      uint32_t aw = 1234, ah = 100;
      check(gui->adjust_size(plugin, &aw, &ah) && aw == 520 && ah == 320,
            "adjust_size clamps to the minimum and keeps the aspect ratio");
      check(gui->set_size(plugin, 1560, 900) && gui->get_size(plugin, &w, &h) &&
                w == 1560 && h == 960,
            "set_size enforces the 1040:640 aspect ratio");
      check(gui->set_size(plugin, 3000, 3000) && gui->get_size(plugin, &w, &h) &&
                w == 2600 && h == 1600,
            "set_size clamps to the maximum scale");
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      check(gui->set_size(plugin, 1040, 640), "set_size back to nominal");
      // A real drag must move a knob.  This catches the X11 event-mask bug
      // where drags produced no MotionNotify and every knob was dead while
      // buttons still worked.
      auto drag = [&](int x, int y, int dy) {
        x += originX;
        y += originY;
        XTestFakeMotionEvent(dpy, -1, x, y, CurrentTime);
        XFlush(dpy);
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        XTestFakeButtonEvent(dpy, 1, True, CurrentTime);
        XFlush(dpy);
        const int steps = 10;
        for (int i = 1; i <= steps; ++i) {
          XTestFakeMotionEvent(dpy, -1, x, y + dy * i / steps, CurrentTime);
          XFlush(dpy);
          std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        XTestFakeButtonEvent(dpy, 1, False, CurrentTime);
        XFlush(dpy);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
      };
      auto selectModel = [&](double model) {
        events.inputs.push_back(paramEvent(0, model));
        clap_input_events_t sel{&events, inSize, inGet};
        params->flush(plugin, &sel, nullptr);
        events.inputs.clear();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
      };
      auto rightClick = [&](int x, int y) {
        XTestFakeMotionEvent(dpy, -1, x, y, CurrentTime);
        XTestFakeButtonEvent(dpy, 3, True, CurrentTime);
        XTestFakeButtonEvent(dpy, 3, False, CurrentTime);
        XFlush(dpy);
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
      };
      auto key = [&](KeySym sym) {
        const KeyCode code = XKeysymToKeycode(dpy, sym);
        XTestFakeKeyEvent(dpy, code, True, CurrentTime);
        XTestFakeKeyEvent(dpy, code, False, CurrentTime);
        XFlush(dpy);
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
      };
      auto paramValue = [&](uint32_t id) {
        double v = 0.0;
        params->get_value(plugin, id, &v);
        return v;
      };

      selectModel(0.0);  // 76Blue
      double inBefore = paramValue(2);
      drag(112, 520, -50);
      std::printf("  76 input %.2f -> %.2f\n", inBefore, paramValue(2));
      check(paramValue(2) > inBefore + 0.05, "dragging 76 INPUT moves it");
      rightClick(930, 500);
      key(XK_minus);
      key(XK_6);
      key(XK_Return);
      check(std::fabs(paramValue(8) - 0.25) < 1e-4,
            "right-click typed value enters -6 dB");
      double outBefore = paramValue(8);
      drag(930, 500, -50);
      std::printf("  76 output %.2f -> %.2f\n", outBefore, paramValue(8));
      check(paramValue(8) > outBefore + 0.05, "dragging 76 OUTPUT moves it");

      selectModel(4.0);  // Xpress: DISTORTION advances on click at (890,260)
      drag(880, 411, 0);  // the DIST 3 button
      std::printf("  Xpress distortion mode -> %.2f\n", paramValue(11));
      check(paramValue(11) == 2.0, "clicking DIST 3 selects that mode");

      // Text values must be readable, not bare numbers.
      {
        char buf[128] = {0};
        params->value_to_text(plugin, 0, 0.0, buf, sizeof(buf));
        check(std::strcmp(buf, "76Blue") == 0, "model reads as a name");
        params->value_to_text(plugin, 11, 2.0, buf, sizeof(buf));
        check(std::strcmp(buf, "Dist 3") == 0, "distortion reads as a mode");
        params->value_to_text(plugin, 13, 0.0, buf, sizeof(buf));
        check(std::strcmp(buf, "Off") == 0, "limiter reads as On/Off");
      }

      // Every model must name itself.  A short table here used to clamp the
      // last three values to "VCA".
      {
        std::set<std::string> names;
        bool allNamed = true;
        for (int m = 0; m < static_cast<int>(comp::Model::Count); ++m) {
          char buf[128] = {0};
          params->value_to_text(plugin, 0, static_cast<double>(m), buf,
                                sizeof(buf));
          if (std::strlen(buf) == 0 ||
              std::strcmp(buf, comp::kModelLabels[m]) != 0) {
            std::printf("  model %d reads as '%s', expected '%s'\n", m, buf,
                        comp::kModelLabels[m]);
            allNamed = false;
          }
          names.insert(buf);
        }
        check(allNamed && names.size() ==
                              static_cast<size_t>(comp::Model::Count),
              "every model reports its own name");
      }

      selectModel(5.0);  // VCA: RATIO knob at (400,424)
      double ratioBefore = paramValue(4);
      drag(400, 424, 60);
      std::printf("  VCA ratio %.2f -> %.2f\n", ratioBefore, paramValue(4));
      check(paramValue(4) < ratioBefore, "dragging VCA RATIO moves it");

      selectModel(2.0);  // 2A: GAIN at (560,446)
      double gainBefore = paramValue(7);
      drag(560, 446, -50);
      std::printf("  2A gain %.2f -> %.2f\n", gainBefore, paramValue(7));
      check(paramValue(7) > gainBefore + 0.05, "dragging 2A GAIN moves it");

      // Mono buffers must not crash: the plugin mirrors the left channel.
      {
        std::vector<float> mono(kFrames);
        float* one[2] = {mono.data(), nullptr};
        clap_audio_buffer_t monoBuf{};
        monoBuf.data32 = one;
        monoBuf.channel_count = 1;
        clap_process_t monoProc{};
        monoProc.frames_count = kFrames;
        monoProc.audio_inputs = &monoBuf;
        monoProc.audio_outputs = &monoBuf;
        monoProc.audio_inputs_count = 1;
        monoProc.audio_outputs_count = 1;
        monoProc.in_events = nullptr;
        monoProc.out_events = nullptr;
        for (uint32_t i = 0; i < kFrames; ++i) {
          mono[i] = 0.3f * std::sin(0.05f * static_cast<float>(i));
        }
        plugin->process(plugin, &monoProc);
        bool ok = true;
        for (uint32_t i = 0; i < kFrames; ++i) {
          if (!std::isfinite(mono[i])) {
            ok = false;
          }
        }
        check(ok, "mono buffers process without crashing");
      }

      // REAPER embedded TCP/MCP strip: paint into a LICE-like bitmap, drag a
      // model-specific control, check model-dependent layout, and double-click
      // the strip to open the floating editor window.
      const auto* embed = static_cast<const reaper::EmbedUI*>(
          plugin->get_extension(plugin, reaper::kExtensionId));
      check(embed != nullptr, "REAPER embedded UI extension");
      if (embed) {
        check(embed->inline_editor(plugin, reaper::WM_IS_SUPPORTED, nullptr,
                                   nullptr) == 1,
              "embedded UI supported");
        check(embed->inline_editor(plugin, reaper::WM_NOBORDER, nullptr,
                                   nullptr) == 1,
              "embedded UI borderless");
        reaper::SizeHints hints{};
        hints.flags = 2;  // MCP context
        check(embed->inline_editor(plugin, reaper::WM_GETMINMAXINFO, nullptr,
                                   &hints) == 1,
              "embedded UI size hints");
        check(hints.preferred_aspect > 0 && hints.preferred_aspect <= 32768 &&
                  hints.min_width <= 72 && hints.min_height <= 64,
              "embedded UI size hints request a tall strip with small minimums");

        const auto listLayout = comp::embed::buildLayout(85.0, 170.0, 0);
        check(listLayout.listMode && listLayout.height > 170.0,
              "narrow embedded strip uses a scrollable single-column layout");
        const auto gridLayout = comp::embed::buildLayout(260.0, 560.0, 0);
        check(!gridLayout.listMode,
              "wide embedded strip uses the compact grid layout");
        auto hasParam = [](const comp::embed::Layout& layout, uint32_t id) {
          for (const auto& cell : layout.cells) {
            if (cell.param == id) return true;
          }
          return false;
        };
        check(hasParam(gridLayout, comp::P_INPUT) &&
                  hasParam(gridLayout, comp::P_MAKEUP),
              "76Blue embedded grid lays out its model controls");
        const auto easyLayout = comp::embed::buildLayout(260.0, 560.0, 9);
        const auto vcaLayout = comp::embed::buildLayout(260.0, 560.0, 5);
        check(hasParam(easyLayout, comp::P_BEEF) &&
                  hasParam(easyLayout, comp::P_EASY_MODE) &&
                  !hasParam(easyLayout, comp::P_VCA_LINK),
              "Easy embedded layout swaps in the Easy controls");
        check(hasParam(vcaLayout, comp::P_VCA_LINK) &&
                  hasParam(vcaLayout, comp::P_VCA_AUTO) &&
                  !hasParam(vcaLayout, comp::P_BEEF),
              "VCA embedded layout swaps in the VCA controls");

        FakeBitmap bitmap(260, 560);
        reaper::DrawInfo draw{};
        draw.context = 2;  // MCP
        draw.dpi = 256;
        draw.width = bitmap.w;
        draw.height = bitmap.h;
        selectModel(0.0);  // 76Blue
        check(embed->inline_editor(plugin, reaper::WM_PAINT, &bitmap, &draw) == 1,
              "embedded UI paints");
        unsigned long long checksum = 0;
        for (unsigned int v : bitmap.pixels) {
          checksum += v;
        }
        check(checksum != 0, "embedded UI bitmap has content");

        const comp::embed::Cell* inputCell = nullptr;
        for (const auto& cell : gridLayout.cells) {
          if (cell.param == comp::P_INPUT) {
            inputCell = &cell;
            break;
          }
        }
        check(inputCell != nullptr, "embedded strip lays out 76 INPUT");
        if (inputCell != nullptr) {
          const double before = paramValue(comp::P_INPUT);
          draw.mouse_x = static_cast<int>(inputCell->x + inputCell->w * 0.5);
          draw.mouse_y = static_cast<int>(inputCell->y + inputCell->h * 0.5);
          embed->inline_editor(plugin, reaper::WM_LBUTTONDOWN, nullptr, &draw);
          draw.mouse_y -= 50;
          embed->inline_editor(plugin, reaper::WM_MOUSEMOVE, nullptr, &draw);
          embed->inline_editor(plugin, reaper::WM_LBUTTONUP, nullptr, &draw);
          const double after = paramValue(comp::P_INPUT);
          std::printf("  embedded 76 INPUT %.2f -> %.2f\n", before, after);
          check(after > before + 0.05, "embedded drag moves 76 INPUT");
        }

        // Repaint Easy through the embedded UI after changing model, then
        // check the model-specific pixels really changed.
        selectModel(9.0);
        FakeBitmap easyBitmap(260, 560);
        reaper::DrawInfo easyDraw = draw;
        easyDraw.mouse_x = 0;
        easyDraw.mouse_y = 0;
        check(embed->inline_editor(plugin, reaper::WM_PAINT, &easyBitmap,
                                   &easyDraw) == 1,
              "embedded UI repaints after model change");
        check(easyBitmap.pixels != bitmap.pixels,
              "embedded strip changes with the selected model");

        // Two plain button-downs at the header open the floating editor via
        // the wrapper's timing detection (REAPER may not send DBLCLK).
        auto countTopLevelCompSuite = [&]() {
          int count = 0;
          Window root = DefaultRootWindow(dpy);
          Window rootRet = 0, parentRet = 0, *kids = nullptr;
          unsigned n = 0;
          if (XQueryTree(dpy, root, &rootRet, &parentRet, &kids, &n)) {
            for (unsigned i = 0; i < n; ++i) {
              char* name = nullptr;
              if (XFetchName(dpy, kids[i], &name) && name) {
                if (std::strcmp(name, "Comp Suite") == 0) {
                  XWindowAttributes a;
                  if (XGetWindowAttributes(dpy, kids[i], &a) &&
                      a.map_state == IsViewable) {
                    ++count;
                  }
                }
                XFree(name);
              }
            }
            if (kids) XFree(kids);
          }
          return count;
        };
        draw.mouse_x = 130;
        draw.mouse_y = 12;
        embed->inline_editor(plugin, reaper::WM_LBUTTONDOWN, nullptr, &draw);
        embed->inline_editor(plugin, reaper::WM_LBUTTONDOWN, nullptr, &draw);
        bool popupOpen = false;
        for (int i = 0; i < 30; ++i) {
          XFlush(dpy);
          if (countTopLevelCompSuite() > 0) {
            popupOpen = true;
            break;
          }
          std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        check(popupOpen, "double-clicking embedded strip opens floating editor");
      }

      gui->hide(plugin);
      gui->destroy(plugin);
      XDestroyWindow(dpy, parent);
      XCloseDisplay(dpy);
      check(true, "gui create/embed/destroy completes");
    } else {
      std::printf("SKIP  editor (no X display)\n");
    }
  }

  plugin->stop_processing(plugin);
  plugin->deactivate(plugin);
  plugin->destroy(plugin);
  entry->deinit();
  dlclose(lib);

  std::printf("%d failure(s)\n", gFailures);
  return gFailures == 0 ? 0 : 1;
}
