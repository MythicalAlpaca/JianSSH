#pragma once

#include "jianssh/ui/surface.hpp"

namespace jianssh::ui {

class SouiCanvas {
public:
    explicit SouiCanvas(SDL_Window* window);
    ~SouiCanvas();
    void begin(int width, int height);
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
