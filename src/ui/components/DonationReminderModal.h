#pragma once
#include "app/DonationReminder.h"

namespace rs::ui {
// Returns true only after the user dismisses an unlocked reminder.
bool DrawDonationReminderModal(app::DonationReminder& reminder, bool canPresent = true);
}  // namespace rs::ui
