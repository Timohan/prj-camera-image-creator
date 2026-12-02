#ifndef HEADLESS_RENDERER_H
#define HEADLESS_RENDERER_H

#include <string>

/*!
 * \brief HeadlessRenderer
 * --takePictures --silent without X: the OpenGL context is made with EGL straight on a GPU (EGL_EXT_platform_device,
 * the NVIDIA driver or Mesa) and a 1920x1080 pbuffer instead of the X window of TgMainWindow, so the creator works also
 * on a computer without X (Ubuntu Server). The scene is rendered once like the first frame of the window with
 * --takePictures (the same GL state: viewport, clear, blending), so the saved pictures and data files are the same.
 */
class HeadlessRenderer
{
public:
    // objectsFile and camerasVisible like MainWindow, gpu: part of the GPU name (GL_RENDERER, case does not matter),
    // for example "4060", empty: the first GPU that is not a software renderer
    static int takePictures(const std::string &objectsFile, int camerasVisible, const std::string &gpu);
};

#endif
