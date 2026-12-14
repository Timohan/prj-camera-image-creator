#ifndef CAMERA_IMAGE_SAVER_H
#define CAMERA_IMAGE_SAVER_H

#include <functional>
#include <string>
#include <vector>
#include <opencv2/core.hpp>
#include "cameraobject.h"
#include "objects_config.h"

/*!
 * \brief CameraImageSaver
 * Saves the image of a camera object as png. The scene is rendered offscreen with
 * the projection of the camera (resolution, focal length, sensor size,
 * principal point, roll), lens distortion is simulated with OpenCV pinhole model
 * (radial k1-k6, tangential p1-p2) or OpenCV fisheye model (k1-k4), then
 * depth of field (aperture, focus distance) is simulated.
 * Distance from the camera to every pixel, camera and lens information and the surface of every pixel
 * (surface number and normal) are saved to binary data file, see saveData() for the format. The data file has
 * also the hidden objects of every pixel: up to HIDDEN_OBJECT_LAYERS objects behind the visible surface, nearest first,
 * and the lights of the scene with the light of every spot light at every pixel (with and without the shadows).
 */
// objects behind the visible surface of a pixel that the data file has (the hidden objects, nearest first)
#define HIDDEN_OBJECT_LAYERS    4
// spot lights of a light pass (rgba of the float framebuffer) and the passes of each kind, so up to 8 spot lights
#define LIGHT_PASS_LIGHTS       4
#define LIGHT_PASS_GROUPS       2

class CameraImageSaver
{
public:
    // renders the scene with the projection and view matrices to the current framebuffer,
    // if distanceFrom is not nullptr, renders distance from it to every pixel and no sky,
    // with surfacePass the normal toward distanceFrom (rgb) and the surface number (alpha) instead of the distance
    typedef std::function<void(const Matrix4x4 &projection, const Matrix4x4 &view,
                               const VECTOR3 *distanceFrom, bool surfacePass)> RenderFunction;

    // what a surface number of the data file is: its class (ObjectClass) and the box of the object of the objects file
    enum ObjectClass : uint32_t {
        ObjectSky = 0,
        ObjectGround = 1,       // the floor (and the direction lines painted on it)
        ObjectUnknown = 2,      // cube, ball, cylinder or cone
        ObjectSedan = 3,        // Car
        ObjectSuv = 4,
        ObjectSportCar = 5,
        ObjectMan = 6,
        ObjectWoman = 7,
        ObjectChild = 8,
    };
    struct SurfaceObject {
        uint32_t surface;       // surface number of the pixels of the data file
        ObjectClass objectClass;
        VECTOR3 position;       // center of the box in opengl units (0 for the sky and the ground)
        VECTOR3 size;           // box sizes in opengl units
        float yaw, pitch, roll; // degrees, as in the objects file
    };
    static ObjectClass getObjectClass(ObjectShape shape);

    static bool save(const CameraObject &camera, const RenderFunction &render, float zNear, float zFar, int supersampling,
                     int cameraNumber, const std::string &imageFilename, const std::string &dataFilename,
                     const std::vector<SurfaceObject> &objects, const std::vector<SpotLightConfig> &lights,
                     const VECTOR3 &ambientLight);
    static CameraObjectConfig getScaledConfig(const CameraObjectConfig &config, float scale);
    // the part of the view of the camera that has pixels in its saved image
    struct LensLimits {
        float area[4];          // pinhole: left, top, right and bottom edge of the rendered undistorted area in pixels
        float maxRadius2;       // pinhole: largest (x/z)^2 + (y/z)^2 of the pixels, larger values are outside of the image
        float maxTheta;         // fisheye: largest angle from the direction of the camera of the pixels (radians)
    };
    static LensLimits getLensLimits(const CameraObjectConfig &config);

private:
    // the hidden objects of the pixels: hiddenSurfaces has the surface numbers of the HIDDEN_OBJECT_LAYERS objects behind
    // the visible surface (CV_32FC4, nearest first, 0 for none), hiddenDistances their distances (opengl units, -1 for none)
    // the light of the pixels: lights has 2*LIGHT_PASS_GROUPS images (CV_32FC4), of every group of LIGHT_PASS_LIGHTS
    // spot lights the light without the shadows and the light that the pixel gets (renderLights())
    static bool createPinholeImage(const CameraObject &camera, const RenderFunction &render,
                                   float zNear, float zFar, int lightCount, cv::Mat *image, cv::Mat *distance,
                                   cv::Mat *surface, cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances,
                                   std::vector<cv::Mat> *lights);
    static bool createFisheyeImage(const CameraObject &camera, const RenderFunction &render,
                                   float zNear, float zFar, int lightCount, cv::Mat *image, cv::Mat *distance,
                                   cv::Mat *surface, cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances,
                                   std::vector<cv::Mat> *lights);
    static bool renderImage(const RenderFunction &render, const Matrix4x4 &projection, const Matrix4x4 &view,
                            const VECTOR3 &position, float zNear, float zFar, int width, int height, int lightCount,
                            cv::Mat *image, cv::Mat *depth, cv::Mat *distance, cv::Mat *surface,
                            cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances, std::vector<cv::Mat> *lights);
    static bool renderLights(const RenderFunction &render, const Matrix4x4 &projection, const Matrix4x4 &view,
                             const VECTOR3 &position, int width, int height, int lightCount, GLuint surfaceBuffer,
                             std::vector<cv::Mat> *lights);
    static bool renderHiddenObjects(const RenderFunction &render, const Matrix4x4 &projection, const Matrix4x4 &view,
                                    const VECTOR3 &position, int width, int height, const cv::Mat &flippedSurface,
                                    GLuint framebuffer, GLuint distanceBuffer, GLuint surfaceBuffer,
                                    cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances);
    static bool saveData(const CameraObject &camera, int cameraNumber, const cv::Mat &distance, const cv::Mat &surface,
                         const cv::Mat &hiddenSurfaces, const cv::Mat &hiddenDistances,
                         const std::vector<cv::Mat> &lightImages, const std::string &filename,
                         const std::vector<SurfaceObject> &objects, const std::vector<SpotLightConfig> &lights,
                         const VECTOR3 &ambientLight);
    static cv::Vec3b sampleLinear(const cv::Mat &image, float column, float row);
    static void shrinkImage(int supersampling, cv::Mat *image, cv::Mat *distance, cv::Mat *surface,
                            cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances, std::vector<cv::Mat> *lights);
    static void applyDepthOfField(const CameraObjectConfig &config, const cv::Mat &depth, cv::Mat *image);
    static cv::TermCriteria getUndistortCriteria();
    static cv::Rect getDistortedArea(const cv::Mat &cameraMatrix, const cv::Mat &distortion, int width, int height);
};

#endif // CAMERA_IMAGE_SAVER_H
