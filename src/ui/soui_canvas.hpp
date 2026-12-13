#pragma once

#include "jianssh/ui/surface.hpp"
#include <string>

namespace jianssh::ui {

class SouiCanvas {
public:
    static void set_font_cache_dir(std::string dir);
    explicit SouiCanvas(SDL_Window* window);
    ~SouiCanvas();
    void begin(int width, int height, float scale = 1.0f);
    void end();
    const void* pixels() const;
    bool presents_directly() const;
#ifdef _WIN32
    bool present_window() const;
#endif
    const char* name() const;
    int width() const;
    int height() const;
    void layer(int depth);
    static SouiCanvas& current();
private:
    friend class Canvas;
    friend struct Font;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace jianssh::ui
