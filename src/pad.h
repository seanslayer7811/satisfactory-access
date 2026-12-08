// A virtual Xbox 360 controller (ViGEmBus driver, through ViGEmClient.dll in
// the mod folder). Satisfactory's menus move with the controller but not with
// the keyboard, so the mod presses the controller's buttons for keyboard
// players. Presses run in order on a worker thread.
#pragma once
#include <string>

namespace Pad {
    void Start(const std::wstring& modDir, void (*log)(const std::wstring&));
    void Stop();
    bool Connected();
    // Button names: up down left right a b x y lb rb lt rt start back ls rs.
    bool Press(const std::string& button, unsigned ms = 70);
}
