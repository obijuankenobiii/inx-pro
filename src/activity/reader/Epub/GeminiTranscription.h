#pragma once

#include <string>

namespace GeminiTranscription {

struct Config {
  std::string provider = "gemini";
  std::string endpoint;
  std::string model = "models/gemini-3.5-flash-lite";
  std::string apiKey;
};

struct Result {
  bool finished = false;
  bool success = false;
  std::string transcript;
  std::string error;
};

bool start(const std::string& wavPath);
Result poll();
bool configured();
Config config();
bool saveConfig(const Config& config);
bool saveApiKey(const std::string& apiKey);
bool clearApiKey();
std::string apiKeyLast4();

}
