#pragma once
namespace xe::ui { class ImGuiDrawer; }
namespace xe::hid { class InputSystem; }
namespace xe::app {
void StartOpening(ui::ImGuiDrawer* drawer, hid::InputSystem* input);
}
