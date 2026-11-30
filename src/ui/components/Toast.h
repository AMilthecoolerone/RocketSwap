#pragma once

#include <string>

namespace rs::ui {

enum class ToastTone { Info, Success, Warning, Error };

// Queues a transient notification in the bottom-right stack.
void PushToast(ToastTone tone, std::string title, std::string message = {});
unsigned int PushProgressToast(std::string title, std::string message = {});
void FinishProgressToast(unsigned int id);

// Drawn by the shell once per frame, after every page.
void DrawToasts();

void ClearToasts();

}  // namespace rs::ui
