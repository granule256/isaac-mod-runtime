#pragma once
#include <array>
#include <cstdint>

namespace isaac::runtime::imgui_input {
// Values/names from the pinned REPENTOGON imgui submodule (0782a345).
// Isaac codes are CustomImGui.h's imGuiToIsaacKey, not ImGui key ordinals.
struct Key {int imgui, isaac, usb; const char* name;};
inline constexpr Key kKeys[] = {
    {512, 258, 43, "Tab"},
    {513, 263, 80, "LeftArrow"},
    {514, 262, 79, "RightArrow"},
    {515, 265, 82, "UpArrow"},
    {516, 264, 81, "DownArrow"},
    {517, 266, 75, "PageUp"},
    {518, 267, 78, "PageDown"},
    {519, 268, 74, "Home"},
    {520, 269, 77, "End"},
    {521, 260, 73, "Insert"},
    {522, 261, 76, "Delete"},
    {523, 259, 42, "Backspace"},
    {524, 32, 44, "Space"},
    {525, 257, 40, "Enter"},
    {526, 256, 41, "Escape"},
    {527, 341, 224, "LeftCtrl"},
    {528, 340, 225, "LeftShift"},
    {529, 342, 226, "LeftAlt"},
    {530, 343, 227, "LeftSuper"},
    {531, 345, 228, "RightCtrl"},
    {532, 344, 229, "RightShift"},
    {533, 346, 230, "RightAlt"},
    {534, 347, 231, "RightSuper"},
    {535, 348, 101, "Menu"},
    {536, 48, 39, "0"},
    {537, 49, 30, "1"},
    {538, 50, 31, "2"},
    {539, 51, 32, "3"},
    {540, 52, 33, "4"},
    {541, 53, 34, "5"},
    {542, 54, 35, "6"},
    {543, 55, 36, "7"},
    {544, 56, 37, "8"},
    {545, 57, 38, "9"},
    {546, 65, 4, "A"},
    {547, 66, 5, "B"},
    {548, 67, 6, "C"},
    {549, 68, 7, "D"},
    {550, 69, 8, "E"},
    {551, 70, 9, "F"},
    {552, 71, 10, "G"},
    {553, 72, 11, "H"},
    {554, 73, 12, "I"},
    {555, 74, 13, "J"},
    {556, 75, 14, "K"},
    {557, 76, 15, "L"},
    {558, 77, 16, "M"},
    {559, 78, 17, "N"},
    {560, 79, 18, "O"},
    {561, 80, 19, "P"},
    {562, 81, 20, "Q"},
    {563, 82, 21, "R"},
    {564, 83, 22, "S"},
    {565, 84, 23, "T"},
    {566, 85, 24, "U"},
    {567, 86, 25, "V"},
    {568, 87, 26, "W"},
    {569, 88, 27, "X"},
    {570, 89, 28, "Y"},
    {571, 90, 29, "Z"},
    {572, 290, 58, "F1"},
    {573, 291, 59, "F2"},
    {574, 292, 60, "F3"},
    {575, 293, 61, "F4"},
    {576, 294, 62, "F5"},
    {577, 295, 63, "F6"},
    {578, 296, 64, "F7"},
    {579, 297, 65, "F8"},
    {580, 298, 66, "F9"},
    {581, 299, 67, "F10"},
    {582, 300, 68, "F11"},
    {583, 301, 69, "F12"},
    {584, -1, 104, "F13"},
    {585, -1, 105, "F14"},
    {586, -1, 106, "F15"},
    {587, -1, 107, "F16"},
    {588, -1, 108, "F17"},
    {589, -1, 109, "F18"},
    {590, -1, 110, "F19"},
    {591, -1, 111, "F20"},
    {592, -1, 112, "F21"},
    {593, -1, 113, "F22"},
    {594, -1, 114, "F23"},
    {595, -1, 115, "F24"},
    {596, 39, 52, "Apostrophe"},
    {597, 44, 54, "Comma"},
    {598, 45, 45, "Minus"},
    {599, 46, 55, "Period"},
    {600, 47, 56, "Slash"},
    {601, 59, 51, "Semicolon"},
    {602, 61, 46, "Equal"},
    {603, 91, 47, "LeftBracket"},
    {604, 92, 49, "Backslash"},
    {605, 93, 48, "RightBracket"},
    {606, 96, 53, "GraveAccent"},
    {607, 280, 57, "CapsLock"},
    {608, 281, 71, "ScrollLock"},
    {609, 282, 83, "NumLock"},
    {610, 283, 70, "PrintScreen"},
    {611, 284, 72, "Pause"},
    {612, 320, 98, "Keypad0"},
    {613, 321, 89, "Keypad1"},
    {614, 322, 90, "Keypad2"},
    {615, 323, 91, "Keypad3"},
    {616, 324, 92, "Keypad4"},
    {617, 325, 93, "Keypad5"},
    {618, 326, 94, "Keypad6"},
    {619, 327, 95, "Keypad7"},
    {620, 328, 96, "Keypad8"},
    {621, 329, 97, "Keypad9"},
    {622, 330, 99, "KeypadDecimal"},
    {623, 331, 84, "KeypadDivide"},
    {624, 332, 85, "KeypadMultiply"},
    {625, 333, 86, "KeypadSubtract"},
    {626, 334, 87, "KeypadAdd"},
    {627, 335, 88, "KeypadEnter"},
    {628, 336, 103, "KeypadEqual"},
    {629, -1, -1, "AppBack"},
    {630, -1, -1, "AppForward"},
    {631, -1, -1, "Oem102"},
    {632, 12, -1, "GamepadStart"},
    {633, 13, -1, "GamepadBack"},
    {634, 4, -1, "GamepadFaceLeft"},
    {635, 5, -1, "GamepadFaceRight"},
    {636, 6, -1, "GamepadFaceUp"},
    {637, 7, -1, "GamepadFaceDown"},
    {638, 0, -1, "GamepadDpadLeft"},
    {639, 1, -1, "GamepadDpadRight"},
    {640, 2, -1, "GamepadDpadUp"},
    {641, 3, -1, "GamepadDpadDown"},
    {642, 8, -1, "GamepadL1"},
    {643, 10, -1, "GamepadR1"},
    {644, 9, -1, "GamepadL2"},
    {645, 11, -1, "GamepadR2"},
    {646, -1, -1, "GamepadL3"},
    {647, -1, -1, "GamepadR3"},
    {648, 0, -1, "GamepadLStickLeft"},
    {649, 1, -1, "GamepadLStickRight"},
    {650, 2, -1, "GamepadLStickUp"},
    {651, 3, -1, "GamepadLStickDown"},
    {652, 4, -1, "GamepadRStickLeft"},
    {653, 5, -1, "GamepadRStickRight"},
    {654, 6, -1, "GamepadRStickUp"},
    {655, 7, -1, "GamepadRStickDown"},
};
inline constexpr int kEscape = 526;
inline constexpr int kKeyboardLast = 628;
inline constexpr int kGamepadFirst = 632;
inline constexpr int kGamepadLast = 655;
struct ClickTracker {
    std::uint64_t last{};float x{},y{};
    bool Observe(std::uint64_t tick,std::uint64_t frequency,float px,float py,float radius) noexcept {
        if(!tick||!frequency)return false;
        const auto elapsed=tick-last;const float dx=px-x,dy=py-y;
        const bool twice=last&&tick>=last&&elapsed<=frequency*3/10&&dx*dx+dy*dy<=radius*radius;
        last=tick;x=px;y=py;return twice;
    }
};
struct Snapshot {
    std::array<std::uint64_t,4> held{};
    bool keyboardAvailable{}, controllerAvailable{};
    void Set(int key) noexcept {if(key>=512&&key<768)held[(key-512)/64]|=1ULL<<((key-512)%64);}
    bool Down(int key) const noexcept {return key>=512&&key<768&&(held[(key-512)/64]&(1ULL<<((key-512)%64)));}
};
inline const Key* Find(int key) noexcept {
    return key>=512&&key<=kGamepadLast?&kKeys[key-512]:nullptr;
}
inline void DecodeKeyboard(Snapshot& out,const std::array<std::uint64_t,4>& usb) noexcept {
    out.keyboardAvailable=true;
    for(const auto& key:kKeys)if(key.usb>=0&&(usb[key.usb/64]&(1ULL<<(key.usb%64))))out.Set(key.imgui);
}
inline void DecodeController(Snapshot& out,std::uint64_t buttons,
    int lx,int ly,int rx,int ry) noexcept {
    out.controllerAvailable=true;
    // nn::hid button bit -> ImGui gamepad key; face positions match PC.
    constexpr unsigned bits[]={10,11,3,0,2,1,12,14,13,15,6,7,8,9,4,5};
    for(unsigned i=0;i<16;++i)if(buttons&(1ULL<<bits[i]))out.Set(kGamepadFirst+static_cast<int>(i));
    // Pinned Win32 backend uses LEFT_THUMB_DEADZONE=7849 on both sticks
    // and considers (value-7849)/(32767-7849)>0.1 pressed.
    const std::int64_t axes[]={-static_cast<std::int64_t>(lx),lx,ly,-static_cast<std::int64_t>(ly),
        -static_cast<std::int64_t>(rx),rx,ry,-static_cast<std::int64_t>(ry)};
    for(unsigned i=0;i<8;++i)if(axes[i]>=10341)out.Set(kGamepadFirst+16+static_cast<int>(i));
}
} // namespace isaac::runtime::imgui_input
