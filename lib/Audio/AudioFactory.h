#pragma once

#include <memory>
#include <string>

class AudioClass;

/** Creates the format-specific streaming decoder for an audiobook path. */
std::unique_ptr<AudioClass> createAudioClass(const std::string& path);
