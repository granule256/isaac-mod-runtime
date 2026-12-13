#pragma once

#include <cstdint>

namespace isaac::runtime {

// First contact for pointing, centroid for two-finger scrolling.
struct TouchContacts {
    int count{}, x{}, y{};
    std::uint32_t id{};
};

struct MouseFrame {
    int x{}, y{}, wheelX{}, wheelY{};
    unsigned buttons{};
    bool down(int index) const noexcept {
        return index >= 0 && index < 8 && (buttons & (1u << index));
    }
};

// One step per native input poll. Button queries never consume a click.
struct TouchMouse {
    MouseFrame state{};
    bool pad{}, aim{}, positioned{}, suppressAim{};
    unsigned aimNotice{};
    std::uintptr_t aimPlayer{};
    float aimX{}, aimY{};
    unsigned aimEdges{};
    bool tracking{}, blocked{}, dragging{}, moved{}, second{}, tapped{};
    TouchContacts start{}, last{};
    unsigned began{}, tapFrame{}, pulseFrame{}, pulse{};
    int residualX{}, residualY{};

    void Cancel(bool wait) noexcept {
        aimPlayer = 0;
        suppressAim = false;
        tracking = dragging = tapped = false;
        blocked = wait;
        pulse = state.buttons = 0;
        state.wheelX = state.wheelY = 0;
    }

    void SetPad(bool enabled) noexcept {
        if (pad == enabled) return;
        Cancel(tracking || blocked);
        pad = enabled;
        if (pad && !positioned) {
            state.x = 640;
            state.y = 360;
            positioned = true;
        }
    }

    void Step(TouchContacts point, unsigned frame, bool capture) noexcept {
        const int n = point.count;
        if (aimNotice) --aimNotice;
        if (capture || blocked || n < 0 || n > 5) { Cancel(n != 0); return; }
        state.wheelX = state.wheelY = 0;
        state.buttons = 0;
        if (!n) {
            if (!tracking) {
                // A 30 Hz consumer can miss a single 60 Hz tap.
                if (frame - pulseFrame < 2) state.buttons = pulse;
                return;
            }
            tracking = false;
            if (!dragging && !moved && start.count <= 3 &&
                (!pad || start.count != 1 || frame - began <= 15)) {
                pulseFrame = frame;
                pulse = state.buttons = 1u << (start.count - 1);
                tapped = start.count == 1;
                tapFrame = frame;
            }
            return;
        }
        pulse = 0;
        if (!tracking || n > start.count) {
            if (tracking && (dragging || moved)) { Cancel(true); return; }
            second = !tracking && tapped && frame - tapFrame <= 18;
            tracking = true;
            tapped = moved = dragging = false;
            start = last = point;
            began = frame;
            residualX = residualY = 0;
        }
        // Partial release never turns a chord into a different button.
        if (n < start.count) return;
        if (n == 1 && point.id != start.id) { Cancel(true); return; }
        const int dx = point.x-last.x, dy = point.y-last.y;
        last = point;
        const int x = point.x-start.x, y = point.y-start.y;
        moved |= x*x+y*y >= 12*12;
        if (n == 5) {
            if (!moved && frame-began >= 60) {
                Cancel(true);
                aim = !aim;
                aimNotice = 90;
            }
            return;
        }
        if (n == 4) {
            if (!moved && frame-began >= 42) SetPad(!pad);
            return;
        }
        positioned = true;
        if (!pad && n > 1) {
            state.x = start.x;
            state.y = start.y;
        }
        if (n == 2) {
            residualX += dx;
            residualY -= dy;
            state.wheelX = residualX/30;
            state.wheelY = residualY/30;
            residualX %= 30;
            residualY %= 30;
        }
        if (n != 1) return;
        if (pad) {
            const int px=state.x+dx, py=state.y+dy;
            state.x = px<0 ? 0 : px>1279 ? 1279 : px;
            state.y = py<0 ? 0 : py>719 ? 719 : py;
        } else {
            state.x = point.x;
            state.y = point.y;
        }
        // Delay the first button just long enough to identify chords.
        if ((!pad || second) && (frame-began >= 3 || moved)) {
            dragging = true;
            state.buttons = 1;
        }
    }
};

// The owner is the game thread, like the existing action edge tables.
inline TouchMouse g_TouchMouse{};
inline bool g_TouchMouseSession{};
inline bool g_TouchMouseOnline{};

// An overlay owns the entire contact sequence, including its release.
inline TouchMouse g_OverlayMouse{};

inline void PollTouchMouse(TouchContacts point, unsigned frame, bool captured) noexcept {
    g_TouchMouse.Step(point, frame, captured || g_TouchMouseOnline);
    g_OverlayMouse.Step(point, frame, !captured || point.count > 3);
}

inline void ResetTouchMouse() noexcept {
    g_TouchMouse = {};
    g_OverlayMouse = {};
    g_TouchMouseSession = false;
}

} // namespace isaac::runtime
