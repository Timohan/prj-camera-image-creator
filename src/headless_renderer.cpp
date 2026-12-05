/*!
 * \file
 * \brief file headless_renderer.cpp
 *
 * --takePictures --silent without X: EGL context on a GPU and a pbuffer
 *
 * Copyright of Timo Hannukkala. All rights reserved.
 *
 * \author Timo Hannukkala <timo.hannukkala@hotmail.com>
 */
#include "headless_renderer.h"
#include <GL/glew.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>
#include "scene/base_scene.h"

// the same size as the window of MainWindow (main.cpp), the view of the scene is rendered into it like into the window
#define HEADLESS_WIDTH      1920
#define HEADLESS_HEIGHT     1080
#define MAX_EGL_DEVICES     16

namespace {

struct EglFunctions {
    PFNEGLQUERYDEVICESEXTPROC queryDevices = nullptr;
    PFNEGLQUERYDEVICESTRINGEXTPROC queryDeviceString = nullptr;
    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay = nullptr;
};

// EGL display, pbuffer and context of one GPU, released by the destructor
class EglContext
{
public:
    EglContext() = default;
    ~EglContext()
    {
        release();
    }
    EglContext(const EglContext &) = delete;
    EglContext &operator=(const EglContext &) = delete;

    // makes the context on the display of the device current, false on failure (the reason to stderr)
    bool create(const EglFunctions &egl, EGLDeviceEXT device, int index)
    {
        m_display = egl.getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, nullptr);
        EGLint major = 0, minor = 0;
        if (m_display == EGL_NO_DISPLAY || !eglInitialize(m_display, &major, &minor)) {
            fprintf(stderr, "EGL device %d: eglInitialize failed (0x%x)\n", index, eglGetError());
            m_display = EGL_NO_DISPLAY;
            return false;
        }
        // like the GLX frame buffer config of TgMainWindowX11: RGBA 8 bits, depth 24, stencil 8
        const EGLint configAttributes[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8,
            EGL_NONE
        };
        EGLConfig config = nullptr;
        EGLint configCount = 0;
        if (!eglChooseConfig(m_display, configAttributes, &config, 1, &configCount) || configCount < 1) {
            fprintf(stderr, "EGL device %d: no RGBA pbuffer config with OpenGL (0x%x)\n", index, eglGetError());
            return false;
        }
        const EGLint pbufferAttributes[] = { EGL_WIDTH, HEADLESS_WIDTH, EGL_HEIGHT, HEADLESS_HEIGHT, EGL_NONE };
        m_surface = eglCreatePbufferSurface(m_display, config, pbufferAttributes);
        if (m_surface == EGL_NO_SURFACE) {
            fprintf(stderr, "EGL device %d: eglCreatePbufferSurface failed (0x%x)\n", index, eglGetError());
            return false;
        }
        if (!eglBindAPI(EGL_OPENGL_API)) {
            fprintf(stderr, "EGL device %d: eglBindAPI(EGL_OPENGL_API) failed (0x%x)\n", index, eglGetError());
            return false;
        }
        // OpenGL 3.0 like the GLX context of TgMainWindowX11
        const EGLint contextAttributes[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3,
            EGL_CONTEXT_MINOR_VERSION, 0,
            EGL_NONE
        };
        m_context = eglCreateContext(m_display, config, EGL_NO_CONTEXT, contextAttributes);
        if (m_context == EGL_NO_CONTEXT) {
            fprintf(stderr, "EGL device %d: eglCreateContext failed (0x%x)\n", index, eglGetError());
            return false;
        }
        if (!eglMakeCurrent(m_display, m_surface, m_surface, m_context)) {
            fprintf(stderr, "EGL device %d: eglMakeCurrent failed (0x%x)\n", index, eglGetError());
            return false;
        }
        return true;
    }

    void release()
    {
        if (m_display == EGL_NO_DISPLAY) {
            return;
        }
        eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (m_context != EGL_NO_CONTEXT) {
            eglDestroyContext(m_display, m_context);
        }
        if (m_surface != EGL_NO_SURFACE) {
            eglDestroySurface(m_display, m_surface);
        }
        eglTerminate(m_display);
        m_display = EGL_NO_DISPLAY;
        m_surface = EGL_NO_SURFACE;
        m_context = EGL_NO_CONTEXT;
    }

private:
    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLSurface m_surface = EGL_NO_SURFACE;
    EGLContext m_context = EGL_NO_CONTEXT;
};

std::string lowerCase(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

bool hasExtension(const char *extensions, const char *name)
{
    if (!extensions) {
        return false;
    }
    const size_t length = strlen(name);
    for (const char *p = strstr(extensions, name); p; p = strstr(p + 1, name)) {
        if ((p == extensions || p[-1] == ' ') && (p[length] == ' ' || p[length] == '\0')) {
            return true;
        }
    }
    return false;
}

}

/*!
 * \brief HeadlessRenderer::takePictures
 * makes the EGL context on the GPU, renders the scene once with the request to save the pictures of the cameras
 * (like MainWindow with --takePictures) and returns
 * \param objectsFile file in <cameraImageOutputDirectory>/camera_objects, empty: objectsFile of general.ini
 * \param camerasVisible 0 or 1, -1: camerasVisible of general.ini
 * \param gpu part of the GPU name, empty: the first GPU that is not a software renderer
 * \return 0 on success
 */
int HeadlessRenderer::takePictures(const std::string &objectsFile, int camerasVisible, const std::string &gpu)
{
    const char *clientExtensions = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
    if (!hasExtension(clientExtensions, "EGL_EXT_device_enumeration")
        || !hasExtension(clientExtensions, "EGL_EXT_platform_device")) {
        fprintf(stderr, "EGL has no EGL_EXT_device_enumeration or EGL_EXT_platform_device, --silent needs the EGL of "
                        "the GPU driver (libEGL, for example the NVIDIA driver)\n");
        return 1;
    }
    EglFunctions egl;
    egl.queryDevices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(eglGetProcAddress("eglQueryDevicesEXT"));
    egl.queryDeviceString = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(
                eglGetProcAddress("eglQueryDeviceStringEXT"));
    egl.getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
                eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (!egl.queryDevices || !egl.queryDeviceString || !egl.getPlatformDisplay) {
        fprintf(stderr, "EGL device functions are missing\n");
        return 1;
    }
    EGLDeviceEXT devices[MAX_EGL_DEVICES];
    EGLint deviceCount = 0;
    if (!egl.queryDevices(MAX_EGL_DEVICES, devices, &deviceCount) || deviceCount < 1) {
        fprintf(stderr, "EGL found no GPU (0x%x)\n", eglGetError());
        return 1;
    }
    const std::string wanted = lowerCase(gpu);
    EglContext context;
    std::string renderer;
    std::vector<std::string> found, drmFiles;
    for (EGLint i=0;i<deviceCount;i++) {
        // Mesa's software renderer (llvmpipe) is also a device
        const char *deviceExtensions = egl.queryDeviceString(devices[i], EGL_EXTENSIONS);
        if (hasExtension(deviceExtensions, "EGL_MESA_device_software")) {
            continue;
        }
        // Mesa lists the cards of the NVIDIA driver again (the same DRM device file), it cannot use them
        if (hasExtension(deviceExtensions, "EGL_EXT_device_drm")) {
            const char *file = egl.queryDeviceString(devices[i], EGL_DRM_DEVICE_FILE_EXT);
            if (file) {
                if (std::find(drmFiles.begin(), drmFiles.end(), file) != drmFiles.end()) {
                    continue;
                }
                drmFiles.push_back(file);
            }
        }
        // the name of the device without a context, so a GPU of another name (for example a card that trains the
        // learner) gets no context at all
        if (!wanted.empty() && hasExtension(deviceExtensions, "EGL_EXT_device_query_name")) {
            const char *deviceName = egl.queryDeviceString(devices[i], EGL_RENDERER_EXT);
            if (deviceName && lowerCase(deviceName).find(wanted) == std::string::npos) {
                found.push_back(deviceName);
                continue;
            }
        }
        if (!context.create(egl, devices[i], i)) {
            context.release();
            continue;
        }
        const GLubyte *name = glGetString(GL_RENDERER);
        renderer = name ? reinterpret_cast<const char *>(name) : "";
        if (wanted.empty() || lowerCase(renderer).find(wanted) != std::string::npos) {
            break;
        }
        found.push_back(renderer);
        renderer.clear();
        context.release();
    }
    if (renderer.empty()) {
        fprintf(stderr, "No GPU%s%s%s for --silent, found:", wanted.empty() ? "" : " with \"", gpu.c_str(),
                wanted.empty() ? "" : "\" in its name");
        for (const std::string &name : found) {
            fprintf(stderr, " \"%s\"", name.c_str());
        }
        fprintf(stderr, found.empty() ? " none\n" : "\n");
        return 1;
    }
    printf("Rendering without X on %s\n", renderer.c_str());
    // GLEW of the distribution is built for GLX: glewInit() loads the OpenGL functions of the current (EGL) context
    // first, then the GLX extensions fail without an X display (GLEW_ERROR_NO_GLX_DISPLAY), that is not needed
    glewExperimental = GL_TRUE;
    const GLenum glewResult = glewInit();
    if (glewResult != GLEW_OK && glewResult != GLEW_ERROR_NO_GLX_DISPLAY) {
        fprintf(stderr, "glewInit failed: %s\n", reinterpret_cast<const char *>(glewGetErrorString(glewResult)));
        return 1;
    }
    // glewInit() can leave a GL error behind
    while (glGetError() != GL_NO_ERROR) {
    }
    {
        BaseScene scene(objectsFile, camerasVisible);
        if (!scene.isLoaded()) {
            // pictures without the missing objects would be wrong training data
            fprintf(stderr, "The scene is not loaded completely (see the errors above), no pictures are taken\n");
            return 1;
        }
        if (scene.initCustomShader()) {
            fprintf(stderr, "Initializing the scene failed\n");
            return 1;
        }
        // the GL state of the first frame of the window (TgMainWindowPrivate::setupViewForRender())
        glViewport(0, 0, HEADLESS_WIDTH, HEADLESS_HEIGHT);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        scene.requestSaveImages();
        scene.customRender(static_cast<float>(HEADLESS_WIDTH), static_cast<float>(HEADLESS_HEIGHT));
        glFinish();
        // the window does not check the GL errors either, so an error is only shown
        const GLenum error = glGetError();
        if (error != GL_NO_ERROR) {
            fprintf(stderr, "OpenGL error 0x%x while rendering\n", error);
        }
    }
    return 0;
}
