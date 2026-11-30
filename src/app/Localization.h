#pragma once

#include <string>
#include <vector>

namespace rs::app {

void SetLanguage(int index);
int CurrentLanguage();
const char* Tr(const char* english);
const std::vector<std::string>& LanguageNames();

}  // namespace rs::app
