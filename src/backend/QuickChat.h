#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>
namespace rs::backend::quickchat {
struct Message {
    bool enabled = true;
    std::string text;
    int channel = 0, key = 0, modifiers = 0, controller = 0, controllerModifier = 0;
};
struct Config {
    bool enabled = false;
    int globalKey = 'T', teamKey = 'Y', openDelay = 60, cooldown = 250;
    std::vector<Message> messages;
};
Config Load();
std::pair<bool, std::string> Save(const Config &config);
std::string KeyName(int key);
std::string ControllerName(int button);
bool Valid(const Config &config, std::string &error);
class Runtime {
  public:
    Runtime();
    ~Runtime();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rs::backend::quickchat
