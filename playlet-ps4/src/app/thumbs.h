#pragma once

#include <memory>
#include <string>

#include "../ui/canvas.h"

// Downloads and decodes video thumbnails on background threads, scaled to the size
// they're drawn at. Get() never blocks: it returns null until the image is ready.
namespace thumbs
{
void Init(int workers);
std::shared_ptr<Image> Get(const std::string& videoId, int w, int h);
bool Update(); // UI thread; true if new images arrived
} // namespace thumbs
