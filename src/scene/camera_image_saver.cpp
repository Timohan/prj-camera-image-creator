#include "camera_image_saver.h"
#include <GL/glew.h>
#include <GL/gl.h>
#include <opencv2/calib3d.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/core/utility.hpp>
#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <fstream>
#include "global_log.h"
#include <math.h>
#include <vector>

#define MM_TO_OPENGL_UNIT           1000.0f
// largest blur radius of the depth of field in pixels
#define DEPTH_OF_FIELD_MAX_RADIUS   32.0f
// count of blur levels the depth of field is interpolated from
#define DEPTH_OF_FIELD_MAX_LEVELS   16
// rendered area for the distortion can be at most this many times the image size
#define DISTORTION_MAX_AREA_RATE    3
// points on each image edge used to find the area the distortion needs
#define DISTORTION_EDGE_POINTS      64
// undistortPoints iterations, OpenCV default 5 iterations does not converge on the image edges
// of strong barrel distortion, iterations stop when the error is below the epsilon in pixels
#define DISTORTION_MAX_ITERATIONS   200
#define DISTORTION_EPSILON_PIXELS   0.001
// fisheye cube face size limits in pixels
#define FISHEYE_MIN_FACE_SIZE       256
#define FISHEYE_MAX_FACE_SIZE       4096
// cube face sees this many pixels more on every side than 90 degrees
#define FISHEYE_FACE_MARGIN_PIXELS  2.0f
#define FISHEYE_NEWTON_ITERATIONS   20
// steps of the angle 0-180 degrees when the largest angle of the fisheye is searched
#define FISHEYE_LIMIT_STEPS         3600
// largest undistorted radius of the image corners is multiplied by this, so the corner pixels are inside of it
#define LENS_LIMIT_MARGIN           1.0001f
// average distance from the earth to the sun in mm, distance of the sky
#define EARTH_ORBIT_DISTANCE_MM     149597870700000.0
// distance map values that are not distances
#define DISTANCE_SKY                -1.0f
#define DISTANCE_NO_VIEW            -2.0f
// camera and lens information block after the distances in the data file
#define DATA_CAMERA_INFO_MAGIC      "CAMI"
#define DATA_CAMERA_INFO_VERSION    2
// surface block after the camera and lens information in the data file
#define DATA_SURFACE_MAGIC          "SURF"
#define DATA_SURFACE_VERSION        1
#define DATA_OBJECTS_MAGIC          "OBJS"
#define DATA_OBJECTS_VERSION        1
// the hidden objects of every pixel, after the objects: "HIDN", version, count of the layers, surfaces and distances
#define DATA_HIDDEN_MAGIC           "HIDN"
#define DATA_HIDDEN_VERSION         1
// the lights of the scene and the light of every pixel, after the hidden objects: "LGHT", version, the lights
#define DATA_LIGHT_MAGIC            "LGHT"
#define DATA_LIGHT_VERSION          1
// texture unit of the surfaces that the peel pass of the hidden objects discards (0 the object textures, 1 the shadow
// map, 2-9 the visibility maps)
#define PEEL_TEXTURE_UNIT           12
// surface numbers of the objects start from this (0 the sky, 1 the floor and the direction lines)
#define SURFACE_FIRST_OBJECT_NUMBER 2

/*!
 * \brief CameraImageSaver::getScaledConfig
 * camera with the same lens and sensor, but scale times the resolution, so the image shows the same view
 * \param config camera
 * \param scale scale of the resolution
 * \return camera of the scaled resolution
 */
CameraObjectConfig CameraImageSaver::getScaledConfig(const CameraObjectConfig &config, float scale)
{
    CameraObjectConfig scaled = config;
    scaled.resolutionWidth = std::max(1.0f, roundf(config.resolutionWidth*scale));
    scaled.resolutionHeight = std::max(1.0f, roundf(config.resolutionHeight*scale));
    // rounding can change the scale a bit, principal point uses the exact scale of the resolution
    const float scaleX = scaled.resolutionWidth/config.resolutionWidth;
    const float scaleY = scaled.resolutionHeight/config.resolutionHeight;
    // pixel centers are at whole numbers, so the edge of the image is at -0.5
    scaled.principalPointX = (config.principalPointX + 0.5f)*scaleX - 0.5f;
    scaled.principalPointY = (config.principalPointY + 0.5f)*scaleY - 0.5f;
    return scaled;
}

/*!
 * \brief CameraImageSaver::getLensLimits
 * finds the part of the view that createPinholeImage() or createFisheyeImage() can show in the image,
 * a direction is in the image if it is inside these limits and its pixel is inside the image,
 * opengl context is needed for the largest framebuffer size
 * \param config camera in the resolution of the saved image
 * \return limits of the lens
 */
CameraImageSaver::LensLimits CameraImageSaver::getLensLimits(const CameraObjectConfig &config)
{
    LensLimits limits;
    const int width = static_cast<int>(lroundf(config.resolutionWidth));
    const int height = static_cast<int>(lroundf(config.resolutionHeight));
    const double fx = config.focalLength*config.resolutionWidth/config.sensorWidth;
    const double fy = config.focalLength*config.resolutionHeight/config.sensorHeight;
    limits.area[0] = -0.5f;
    limits.area[1] = -0.5f;
    limits.area[2] = static_cast<float>(width) - 0.5f;
    limits.area[3] = static_cast<float>(height) - 0.5f;
    limits.maxRadius2 = FLT_MAX;
    limits.maxTheta = static_cast<float>(M_PI);
    if (config.fisheye) {
        const double k[4] = { config.fisheyeDistortion[0], config.fisheyeDistortion[1],
                              config.fisheyeDistortion[2], config.fisheyeDistortion[3] };
        // Newton's method of createFisheyeImage() needs a growing distorted angle
        double maxTheta = std::min(M_PI, config.fieldOfView/2.0*M_PI/180.0);
        for (int i=1;i<=FISHEYE_LIMIT_STEPS;i++) {
            const double theta = M_PI*static_cast<double>(i)/FISHEYE_LIMIT_STEPS;
            const double theta2 = theta*theta;
            if (1.0 + theta2*(3.0*k[0] + theta2*(5.0*k[1] + theta2*(7.0*k[2] + theta2*9.0*k[3]))) <= 0.0) {
                maxTheta = std::min(maxTheta, theta);
                break;
            }
        }
        limits.maxTheta = static_cast<float>(maxTheta);
        return limits;
    }
    const cv::Mat cameraMatrix = (cv::Mat_<double>(3, 3) <<
                                  fx, 0.0, config.principalPointX,
                                  0.0, fy, config.principalPointY,
                                  0.0, 0.0, 1.0);
    const cv::Mat distortion = (cv::Mat_<double>(1, 8) <<
                                config.radialDistortion[0], config.radialDistortion[1],
                                config.tangentialDistortion[0], config.tangentialDistortion[1],
                                config.radialDistortion[2], config.radialDistortion[3],
                                config.radialDistortion[4], config.radialDistortion[5]);
    if (cv::countNonZero(distortion) == 0) {
        return limits;
    }
    const cv::Rect area = getDistortedArea(cameraMatrix, distortion, width, height);
    limits.area[0] = static_cast<float>(area.x) - 0.5f;
    limits.area[1] = static_cast<float>(area.y) - 0.5f;
    limits.area[2] = static_cast<float>(area.x + area.width) - 0.5f;
    limits.area[3] = static_cast<float>(area.y + area.height) - 0.5f;
    // the distortion can turn back outside of the image, so the undistorted radius is limited to the image corners
    std::vector<cv::Point2f> edgePoints, undistortedPoints;
    for (int i=0;i<=DISTORTION_EDGE_POINTS;i++) {
        const float rate = static_cast<float>(i)/static_cast<float>(DISTORTION_EDGE_POINTS);
        const float x = rate*static_cast<float>(width) - 0.5f;
        const float y = rate*static_cast<float>(height) - 0.5f;
        edgePoints.push_back(cv::Point2f(x, -0.5f));
        edgePoints.push_back(cv::Point2f(x, static_cast<float>(height) - 0.5f));
        edgePoints.push_back(cv::Point2f(-0.5f, y));
        edgePoints.push_back(cv::Point2f(static_cast<float>(width) - 0.5f, y));
    }
    cv::undistortPoints(edgePoints, undistortedPoints, cameraMatrix, distortion, cv::noArray(), cv::noArray(),
                        getUndistortCriteria());
    float maxRadius2 = 0.0f;
    for (const cv::Point2f &point : undistortedPoints) {
        maxRadius2 = std::max(maxRadius2, point.x*point.x + point.y*point.y);
    }
    limits.maxRadius2 = maxRadius2*LENS_LIMIT_MARGIN;
    return limits;
}

/*!
 * \brief CameraImageSaver::save
 * \param camera camera object to save the image of
 * \param render renders the scene
 * \param zNear near plane
 * \param zFar far plane
 * \param supersampling image is rendered supersampling times larger in width and height and shrunk to the resolution
 * of the camera: colors are averaged and distance is the lower median of the distances of the pixel,
 * so it is a distance of the surface that covers most of the pixel (sky and no view count as farthest),
 * surface number and normal are of the same rendered pixel as the distance
 * \param cameraNumber number of the camera (1-cameraCount), it is saved to the data file
 * \param imageFilename full path of the png file
 * \param dataFilename full path of the binary data file, if it is empty, only the png file is saved
 * \param objects what the surface numbers are (sky, ground and every object), saved to the data file
 * \return true on success
 */
bool CameraImageSaver::save(const CameraObject &camera, const RenderFunction &render, float zNear, float zFar, int supersampling,
                            int cameraNumber, const std::string &imageFilename, const std::string &dataFilename,
                            const std::vector<SurfaceObject> &objects, const std::vector<SpotLightConfig> &lights,
                            const VECTOR3 &ambientLight)
{
    cv::Mat image, distance, surface, hiddenSurfaces, hiddenDistances;
    std::vector<cv::Mat> lightImages;
    supersampling = std::max(1, supersampling);
    CameraObject renderCamera;
    renderCamera.setup(getScaledConfig(camera.getConfig(), static_cast<float>(supersampling)), 1.0f);
    const int lightCount = std::min(static_cast<int>(lights.size()), LIGHT_PASS_LIGHTS*LIGHT_PASS_GROUPS);
    const bool success = camera.getConfig().fisheye
                         ? createFisheyeImage(renderCamera, render, zNear, zFar, lightCount, &image, &distance, &surface,
                                              &hiddenSurfaces, &hiddenDistances, &lightImages)
                         : createPinholeImage(renderCamera, render, zNear, zFar, lightCount, &image, &distance, &surface,
                                              &hiddenSurfaces, &hiddenDistances, &lightImages);
    if (!success) {
        return false;
    }
    if (supersampling > 1) {
        shrinkImage(supersampling, &image, &distance, &surface, &hiddenSurfaces, &hiddenDistances, &lightImages);
    }
    if (!cv::imwrite(imageFilename, image)) {
        TG_ERROR_LOG("Cannot save", imageFilename);
        return false;
    }
    if (dataFilename.empty()) {
        return true;
    }
    std::vector<SpotLightConfig> savedLights(lights.begin(), lights.begin() + lightCount);
    return saveData(camera, cameraNumber, distance, surface, hiddenSurfaces, hiddenDistances, lightImages, dataFilename,
                    objects, savedLights, ambientLight);
}

/*!
 * \brief CameraImageSaver::getObjectClass
 * \return class of the object of the shape in the data file
 */
CameraImageSaver::ObjectClass CameraImageSaver::getObjectClass(ObjectShape shape)
{
    switch (shape) {
    case ObjectShape::Car:
    case ObjectShape::MercedesSClass:
        return ObjectSedan;
    case ObjectShape::Suv:
    case ObjectShape::ToyotaFortuner:
        return ObjectSuv;
    case ObjectShape::SportCar:
    case ObjectShape::AudiR8:
        return ObjectSportCar;
    case ObjectShape::Man:
        return ObjectMan;
    case ObjectShape::Woman:
        return ObjectWoman;
    case ObjectShape::Child:
        return ObjectChild;
    default:
        return ObjectUnknown;
    }
}

/*!
 * \brief CameraImageSaver::shrinkImage
 * shrinks the image, distance and surface supersampling times smaller in width and height,
 * colors are the average of the pixels and distance is the lower median of the distances of the pixels,
 * surface is of the same pixel as the median distance (surfaces are not mixed), the hidden objects too
 * \param supersampling size of the pixel block that becomes one pixel
 * \param image BGR image, its size must be divisible by supersampling
 * \param distance distance of every pixel, DISTANCE_SKY or DISTANCE_NO_VIEW
 * \param surface normal and surface number of every pixel (CV_32FC4)
 * \param hiddenSurfaces, hiddenDistances the hidden objects of every pixel (CV_32FC4)
 * \param lights the light of every pixel (CV_32FC4 images, renderLights()), of the same pixel as the surface
 */
void CameraImageSaver::shrinkImage(int supersampling, cv::Mat *image, cv::Mat *distance, cv::Mat *surface,
                                   cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances, std::vector<cv::Mat> *lights)
{
    const int width = image->cols/supersampling;
    const int height = image->rows/supersampling;
    cv::Mat smallImage;
    cv::resize(*image, smallImage, cv::Size(width, height), 0.0, 0.0, cv::INTER_AREA);

    // sky is farther than any distance and no view is the farthest
    auto order = [](float value) {
        if (value >= 0.0f) {
            return value;
        }
        return value == DISTANCE_SKY ? FLT_MAX/2.0f : FLT_MAX;
    };
    cv::Mat smallDistance(height, width, CV_32FC1);
    cv::Mat smallSurface(height, width, CV_32FC4);
    cv::Mat smallHiddenSurfaces(height, width, CV_32FC4), smallHiddenDistances(height, width, CV_32FC4);
    std::vector<cv::Mat> smallLights;
    for (size_t i=0;i<lights->size();i++) {
        smallLights.push_back(cv::Mat(height, width, CV_32FC4));
    }
    // pixels of the block as (row, column), so the surface of the median pixel is known
    std::vector<cv::Point> block(static_cast<size_t>(supersampling*supersampling));
    const size_t median = (block.size() - 1)/2;
    for (int y=0;y<height;y++) {
        for (int x=0;x<width;x++) {
            size_t i = 0;
            for (int by=0;by<supersampling;by++) {
                for (int bx=0;bx<supersampling;bx++) {
                    block[i++] = cv::Point(x*supersampling + bx, y*supersampling + by);
                }
            }
            std::nth_element(block.begin(), block.begin() + static_cast<long>(median), block.end(),
                             [&order, distance](const cv::Point &a, const cv::Point &b) {
                                 return order(distance->at<float>(a)) < order(distance->at<float>(b));
                             });
            smallDistance.at<float>(y, x) = distance->at<float>(block[median]);
            smallSurface.at<cv::Vec4f>(y, x) = surface->at<cv::Vec4f>(block[median]);
            smallHiddenSurfaces.at<cv::Vec4f>(y, x) = hiddenSurfaces->at<cv::Vec4f>(block[median]);
            smallHiddenDistances.at<cv::Vec4f>(y, x) = hiddenDistances->at<cv::Vec4f>(block[median]);
            for (size_t i=0;i<lights->size();i++) {
                smallLights[i].at<cv::Vec4f>(y, x) = (*lights)[i].at<cv::Vec4f>(block[median]);
            }
        }
    }
    *image = smallImage;
    *distance = smallDistance;
    *surface = smallSurface;
    *hiddenSurfaces = smallHiddenSurfaces;
    *hiddenDistances = smallHiddenDistances;
    *lights = smallLights;
}

/*!
 * \brief CameraImageSaver::saveData
 * saves binary data file (native byte order, little-endian on x86):
 * uint32_t width, uint32_t height,
 * double distance in mm for every pixel row by row from the top left pixel, sky is as far
 * as earth's orbit and pixels that do not see anything (outside of the lens field of view) are 0,
 * then camera and lens information:
 * char[4] "CAMI", uint32_t version (2), uint32_t camera number, uint32_t distortion model (0 pinhole, 1 fisheye),
 * and doubles: position x/y/z (mm), direction x/y/z, up vector x/y/z (with roll), roll (degrees),
 * focal length (mm), sensor width/height (mm), resolution width/height (pixels),
 * focal length x/y (pixels), principal point x/y (pixels), radial distortion k1-k6,
 * tangential distortion p1-p2, fisheye distortion k1-k4, field of view (degrees),
 * aperture (f-number), focus distance (mm), yaw (degrees, 0 is +z, positive turns to +x),
 * pitch (degrees, positive is up),
 * then surface of every pixel:
 * char[4] "SURF", uint32_t version (1), uint32_t surface number of every pixel row by row (0 is the sky and pixels
 * that do not see anything, 1 is the floor and the direction lines on it, 2 is the first cube, then the other cubes
 * and the camera objects), then float normal x/y/z of every pixel row by row (unit vector in the world, turned toward
 * the camera, 0 if the surface number is 0). Pixels of the same object have the same surface number, a flat face
 * of an object is its pixels that have the same normal,
 * then what the surface numbers are:
 * char[4] "OBJS", uint32_t version (1), uint32_t count, then for every surface uint32_t surface number, uint32_t
 * class (ObjectClass: 0 sky, 1 ground, 2 unknown object (cube, ball, cylinder or cone), 3 sedan car, 4 SUV, 5 sports
 * car, 6 man, 7 woman, 8 child) and doubles: center x/y/z of the box of the object (mm), sizes x/y/z of the box (mm),
 * yaw, pitch and roll (degrees) as in the objects file, all 0 for the sky and the ground. A car or a person fills its
 * box (its front is +z of the box before yaw, it stands on the bottom of the box), so the box gives its type, size,
 * position and heading.
 * Then the hidden objects of every pixel: char[4] "HIDN", uint32_t version (1), uint32_t count of the layers
 * (HIDDEN_OBJECT_LAYERS, 4), then of every layer the uint32_t surface number of every pixel row by row, then of every
 * layer the float distance (mm) of every pixel row by row. Layer 1 is the nearest object behind the visible surface of
 * the pixel (where the ray of the pixel enters it), layer 2 the next one and so on; the floor, the sky and the object
 * of the visible surface are not hidden objects, a pixel with fewer hidden objects has surface 0 and distance 0 in the
 * other layers. The surface numbers are the same as in "SURF" and "OBJS", so a car fully behind a cube has its
 * class and box in "OBJS" and its pixels here.
 * Then the lights: char[4] "LGHT", uint32_t version (1), uint32_t count of the spot lights, doubles: ambient light r/g/b,
 * then of every spot light doubles: position x/y/z (mm), direction x/y/z (unit vector, where the light points to),
 * inner angle and outer angle (degrees from the direction: full light inside the inner angle, none outside the outer
 * angle) and color r/g/b (its strength too, 1.0/1.0/1.0 is white of the full strength), then of every spot light the
 * uint8_t light without the shadows of every pixel row by row, then of every spot light the uint8_t light that the
 * pixel gets of every pixel row by row (0-255 for 0.0-1.0, without the color of the light: diffuse*spot and
 * diffuse*spot*shadow of the shader, pixels that see nothing or the sky have 0). The color of a pixel is its own color
 * times ambient + the sum of color*light of the spot lights, so a shadow is where the light without the shadows is
 * larger than the light that the pixel gets (a darker area of the same plane) and the light of a spot light makes a
 * brighter area of the same plane.
 * World coordinates: x right, y up, z forward (left-handed).
 * \param camera camera object
 * \param cameraNumber number of the camera
 * \param distance distance of every pixel in opengl units, DISTANCE_SKY or DISTANCE_NO_VIEW
 * \param surface normal (rgb) and surface number (alpha) of every pixel
 * \param hiddenSurfaces, hiddenDistances the hidden objects of every pixel (CV_32FC4, 0 and -1 for none)
 * \param lightImages the light of every pixel (renderLights())
 * \param filename full path of the data file
 * \param objects what the surface numbers are
 * \param lights, ambientLight the lights of the scene
 * \return true on success
 */
bool CameraImageSaver::saveData(const CameraObject &camera, int cameraNumber, const cv::Mat &distance, const cv::Mat &surface,
                                const cv::Mat &hiddenSurfaces, const cv::Mat &hiddenDistances,
                                const std::vector<cv::Mat> &lightImages, const std::string &filename,
                                const std::vector<SurfaceObject> &objects, const std::vector<SpotLightConfig> &lights,
                                const VECTOR3 &ambientLight)
{
    std::ofstream file(filename, std::ios::binary);
    if (!file.is_open()) {
        TG_ERROR_LOG("Cannot save", filename);
        return false;
    }
    auto writeUint32 = [&file](uint32_t value) {
        file.write(reinterpret_cast<const char *>(&value), sizeof(value));
    };
    auto writeDouble = [&file](double value) {
        file.write(reinterpret_cast<const char *>(&value), sizeof(value));
    };
    auto writeVector = [&writeDouble](const VECTOR3 &vector, double multiplier) {
        writeDouble(static_cast<double>(vector.x)*multiplier);
        writeDouble(static_cast<double>(vector.y)*multiplier);
        writeDouble(static_cast<double>(vector.z)*multiplier);
    };

    writeUint32(static_cast<uint32_t>(distance.cols));
    writeUint32(static_cast<uint32_t>(distance.rows));
    std::vector<double> row(static_cast<size_t>(distance.cols));
    for (int y=0;y<distance.rows;y++) {
        for (int x=0;x<distance.cols;x++) {
            const float value = distance.at<float>(y, x);
            double millimeters = 0.0;
            if (value == DISTANCE_SKY) {
                millimeters = EARTH_ORBIT_DISTANCE_MM;
            } else if (value >= 0.0f) {
                millimeters = static_cast<double>(value)*MM_TO_OPENGL_UNIT;
            }
            row[static_cast<size_t>(x)] = millimeters;
        }
        file.write(reinterpret_cast<const char *>(row.data()), static_cast<std::streamsize>(row.size()*sizeof(double)));
    }

    const CameraObjectConfig &config = camera.getConfig();
    file.write(DATA_CAMERA_INFO_MAGIC, 4);
    writeUint32(DATA_CAMERA_INFO_VERSION);
    writeUint32(static_cast<uint32_t>(cameraNumber));
    writeUint32(config.fisheye ? 1 : 0);
    writeVector(camera.getPosition(), MM_TO_OPENGL_UNIT);
    writeVector(camera.getDirection(), 1.0);
    writeVector(camera.getUpVector(), 1.0);
    writeDouble(config.roll);
    writeDouble(config.focalLength);
    writeDouble(config.sensorWidth);
    writeDouble(config.sensorHeight);
    writeDouble(config.resolutionWidth);
    writeDouble(config.resolutionHeight);
    writeDouble(static_cast<double>(config.focalLength)*config.resolutionWidth/config.sensorWidth);
    writeDouble(static_cast<double>(config.focalLength)*config.resolutionHeight/config.sensorHeight);
    writeDouble(config.principalPointX);
    writeDouble(config.principalPointY);
    for (float k : config.radialDistortion) {
        writeDouble(k);
    }
    for (float p : config.tangentialDistortion) {
        writeDouble(p);
    }
    for (float k : config.fisheyeDistortion) {
        writeDouble(k);
    }
    writeDouble(config.fieldOfView);
    writeDouble(config.aperture);
    writeDouble(static_cast<double>(config.focusDistance)*MM_TO_OPENGL_UNIT);
    const VECTOR3 direction = camera.getDirection();
    writeDouble(atan2(static_cast<double>(direction.x), static_cast<double>(direction.z))*180.0/M_PI);
    writeDouble(asin(std::max(-1.0, std::min(1.0, static_cast<double>(direction.y))))*180.0/M_PI);

    file.write(DATA_SURFACE_MAGIC, 4);
    writeUint32(DATA_SURFACE_VERSION);
    std::vector<uint32_t> surfaceRow(static_cast<size_t>(surface.cols));
    for (int y=0;y<surface.rows;y++) {
        for (int x=0;x<surface.cols;x++) {
            // surface number is a whole number in the float framebuffer, pixels without distance have no surface
            const float value = distance.at<float>(y, x) >= 0.0f ? surface.at<cv::Vec4f>(y, x)[3] : 0.0f;
            surfaceRow[static_cast<size_t>(x)] = static_cast<uint32_t>(std::max(0L, lroundf(value)));
        }
        file.write(reinterpret_cast<const char *>(surfaceRow.data()), static_cast<std::streamsize>(surfaceRow.size()*sizeof(uint32_t)));
    }
    std::vector<float> normalRow(static_cast<size_t>(surface.cols)*3);
    for (int y=0;y<surface.rows;y++) {
        for (int x=0;x<surface.cols;x++) {
            const cv::Vec4f &value = surface.at<cv::Vec4f>(y, x);
            const bool hasSurface = distance.at<float>(y, x) >= 0.0f && lroundf(value[3]) > 0;
            for (int i=0;i<3;i++) {
                normalRow[static_cast<size_t>(x)*3 + static_cast<size_t>(i)] = hasSurface ? value[i] : 0.0f;
            }
        }
        file.write(reinterpret_cast<const char *>(normalRow.data()), static_cast<std::streamsize>(normalRow.size()*sizeof(float)));
    }

    file.write(DATA_OBJECTS_MAGIC, 4);
    writeUint32(DATA_OBJECTS_VERSION);
    writeUint32(static_cast<uint32_t>(objects.size()));
    for (const SurfaceObject &object : objects) {
        writeUint32(object.surface);
        writeUint32(object.objectClass);
        writeVector(object.position, MM_TO_OPENGL_UNIT);
        writeVector(object.size, MM_TO_OPENGL_UNIT);
        writeDouble(object.yaw);
        writeDouble(object.pitch);
        writeDouble(object.roll);
    }

    file.write(DATA_HIDDEN_MAGIC, 4);
    writeUint32(DATA_HIDDEN_VERSION);
    writeUint32(HIDDEN_OBJECT_LAYERS);
    for (int layer=0;layer<HIDDEN_OBJECT_LAYERS;layer++) {
        for (int y=0;y<distance.rows;y++) {
            for (int x=0;x<distance.cols;x++) {
                // pixels that do not see anything have no hidden objects
                const float value = distance.at<float>(y, x) >= 0.0f ? hiddenSurfaces.at<cv::Vec4f>(y, x)[layer] : 0.0f;
                surfaceRow[static_cast<size_t>(x)] = static_cast<uint32_t>(std::max(0L, lroundf(value)));
            }
            file.write(reinterpret_cast<const char *>(surfaceRow.data()), static_cast<std::streamsize>(surfaceRow.size()*sizeof(uint32_t)));
        }
    }
    std::vector<float> hiddenRow(static_cast<size_t>(distance.cols));
    for (int layer=0;layer<HIDDEN_OBJECT_LAYERS;layer++) {
        for (int y=0;y<distance.rows;y++) {
            for (int x=0;x<distance.cols;x++) {
                const bool hidden = distance.at<float>(y, x) >= 0.0f && lroundf(hiddenSurfaces.at<cv::Vec4f>(y, x)[layer]) > 0;
                hiddenRow[static_cast<size_t>(x)] = hidden ? hiddenDistances.at<cv::Vec4f>(y, x)[layer]*MM_TO_OPENGL_UNIT : 0.0f;
            }
            file.write(reinterpret_cast<const char *>(hiddenRow.data()), static_cast<std::streamsize>(hiddenRow.size()*sizeof(float)));
        }
    }

    file.write(DATA_LIGHT_MAGIC, 4);
    writeUint32(DATA_LIGHT_VERSION);
    writeUint32(static_cast<uint32_t>(lights.size()));
    writeVector(ambientLight, 1.0);
    for (const SpotLightConfig &light : lights) {
        writeVector(light.position, MM_TO_OPENGL_UNIT);
        writeVector(Math3D::Vec3Normalize(light.direction), 1.0);
        writeDouble(light.innerAngle);
        writeDouble(light.outerAngle);
        writeVector(light.color, 1.0);
    }
    std::vector<uint8_t> lightRow(static_cast<size_t>(distance.cols));
    for (int kind=0;kind<2;kind++) {
        for (size_t light=0;light<lights.size();light++) {
            const cv::Mat &values = lightImages[2*(light/LIGHT_PASS_LIGHTS) + static_cast<size_t>(kind)];
            const int channel = static_cast<int>(light%LIGHT_PASS_LIGHTS);
            for (int y=0;y<distance.rows;y++) {
                for (int x=0;x<distance.cols;x++) {
                    // pixels that see nothing or the sky get no light of the spot lights
                    const bool hasSurface = distance.at<float>(y, x) >= 0.0f;
                    const float value = hasSurface ? values.at<cv::Vec4f>(y, x)[channel] : 0.0f;
                    lightRow[static_cast<size_t>(x)] = static_cast<uint8_t>(lroundf(std::max(0.0f, std::min(1.0f, value))*255.0f));
                }
                file.write(reinterpret_cast<const char *>(lightRow.data()), static_cast<std::streamsize>(lightRow.size()));
            }
        }
    }

    if (!file.good()) {
        TG_ERROR_LOG("Cannot save", filename);
        return false;
    }
    return true;
}

/*!
 * \brief CameraImageSaver::createPinholeImage
 * creates the image of the OpenCV pinhole camera model with radial (k1-k6) and tangential (p1-p2) distortion
 * \param image returns the BGR image
 * \param distance returns distance of every pixel
 * \param surface returns normal and surface number of every pixel
 * \param hiddenSurfaces, hiddenDistances return the hidden objects of every pixel (renderHiddenObjects())
 * \param lightCount, lights the spot lights and returns their light at every pixel (renderLights())
 * \return true on success
 */
bool CameraImageSaver::createPinholeImage(const CameraObject &camera, const RenderFunction &render,
                                          float zNear, float zFar, int lightCount, cv::Mat *image, cv::Mat *distance,
                                          cv::Mat *surface, cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances,
                                          std::vector<cv::Mat> *lights)
{
    const CameraObjectConfig &config = camera.getConfig();
    const int width = static_cast<int>(lroundf(config.resolutionWidth));
    const int height = static_cast<int>(lroundf(config.resolutionHeight));
    const double fx = config.focalLength*config.resolutionWidth/config.sensorWidth;
    const double fy = config.focalLength*config.resolutionHeight/config.sensorHeight;
    const cv::Mat cameraMatrix = (cv::Mat_<double>(3, 3) <<
                                  fx, 0.0, config.principalPointX,
                                  0.0, fy, config.principalPointY,
                                  0.0, 0.0, 1.0);
    // OpenCV order is k1, k2, p1, p2, k3, k4, k5, k6
    const cv::Mat distortion = (cv::Mat_<double>(1, 8) <<
                                config.radialDistortion[0], config.radialDistortion[1],
                                config.tangentialDistortion[0], config.tangentialDistortion[1],
                                config.radialDistortion[2], config.radialDistortion[3],
                                config.radialDistortion[4], config.radialDistortion[5]);
    const bool hasDistortion = cv::countNonZero(distortion) > 0;
    // distorted image needs pixels from outside of the undistorted image, so render a larger area
    const cv::Rect area = hasDistortion ? getDistortedArea(cameraMatrix, distortion, width, height)
                                        : cv::Rect(0, 0, width, height);
    cv::Mat depth;

    // OpenCV pixel centers are at whole numbers, so the edge of the first pixel is at -0.5
    const Matrix4x4 projection = camera.getImageProjectionMatrix(static_cast<float>(area.x) - 0.5f,
                                                                 static_cast<float>(area.y) - 0.5f,
                                                                 static_cast<float>(area.width),
                                                                 static_cast<float>(area.height),
                                                                 zNear, zFar);
    if (!renderImage(render, projection, camera.getViewMatrix(), camera.getPosition(), zNear, zFar,
                     area.width, area.height, lightCount, image, &depth, distance, surface, hiddenSurfaces, hiddenDistances,
                     lights)) {
        return false;
    }
    applyDepthOfField(config, depth, image);

    if (hasDistortion) {
        // undistortPoints gives for every pixel of the distorted image its place in the undistorted image
        std::vector<cv::Point2f> distortedPoints, undistortedPoints;
        distortedPoints.reserve(static_cast<size_t>(width)*static_cast<size_t>(height));
        for (int y=0;y<height;y++) {
            for (int x=0;x<width;x++) {
                distortedPoints.push_back(cv::Point2f(static_cast<float>(x), static_cast<float>(y)));
            }
        }
        cv::undistortPoints(distortedPoints, undistortedPoints, cameraMatrix, distortion, cv::noArray(), cameraMatrix,
                            getUndistortCriteria());
        cv::Mat mapX(height, width, CV_32FC1), mapY(height, width, CV_32FC1);
        for (int y=0;y<height;y++) {
            for (int x=0;x<width;x++) {
                const cv::Point2f &point = undistortedPoints[static_cast<size_t>(y*width + x)];
                mapX.at<float>(y, x) = point.x - static_cast<float>(area.x);
                mapY.at<float>(y, x) = point.y - static_cast<float>(area.y);
            }
        }
        cv::Mat distorted, distortedDistance, distortedSurface;
        cv::remap(*image, distorted, mapX, mapY, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));
        // distances and surfaces of different objects must not be mixed
        cv::remap(*distance, distortedDistance, mapX, mapY, cv::INTER_NEAREST, cv::BORDER_CONSTANT, cv::Scalar(DISTANCE_NO_VIEW));
        cv::remap(*surface, distortedSurface, mapX, mapY, cv::INTER_NEAREST, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0, 0));
        cv::Mat distortedHiddenSurfaces, distortedHiddenDistances;
        cv::remap(*hiddenSurfaces, distortedHiddenSurfaces, mapX, mapY, cv::INTER_NEAREST, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0, 0));
        cv::remap(*hiddenDistances, distortedHiddenDistances, mapX, mapY, cv::INTER_NEAREST, cv::BORDER_CONSTANT,
                  cv::Scalar(-1, -1, -1, -1));
        *image = distorted;
        *distance = distortedDistance;
        *surface = distortedSurface;
        *hiddenSurfaces = distortedHiddenSurfaces;
        *hiddenDistances = distortedHiddenDistances;
        for (cv::Mat &values : *lights) {
            cv::Mat distortedValues;
            cv::remap(values, distortedValues, mapX, mapY, cv::INTER_NEAREST, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0, 0));
            values = distortedValues;
        }
    }
    return true;
}

/*!
 * \brief CameraImageSaver::createFisheyeImage
 * creates the image of the OpenCV fisheye camera model (k1-k4):
 * distorted angle theta_d = theta*(1 + k1*theta^2 + k2*theta^4 + k3*theta^6 + k4*theta^8),
 * pixel = focal length in pixels * theta_d * (direction on the image) + principal point.
 * Fisheye can see 180 degrees or more, so the scene is rendered to 6 faces of a cube
 * around the camera and every pixel takes its color from the face its ray hits.
 * Rays wider than the field of view of the lens are black.
 * \param image returns the BGR image
 * \param distance returns distance of every pixel
 * \param surface returns normal and surface number of every pixel
 * \param hiddenSurfaces, hiddenDistances return the hidden objects of every pixel (renderHiddenObjects())
 * \param lightCount, lights the spot lights and returns their light at every pixel (renderLights())
 * \return true on success
 */
bool CameraImageSaver::createFisheyeImage(const CameraObject &camera, const RenderFunction &render,
                                          float zNear, float zFar, int lightCount, cv::Mat *image, cv::Mat *distance,
                                          cv::Mat *surface, cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances,
                                          std::vector<cv::Mat> *lights)
{
    const CameraObjectConfig &config = camera.getConfig();
    const int width = static_cast<int>(lroundf(config.resolutionWidth));
    const int height = static_cast<int>(lroundf(config.resolutionHeight));
    const double fx = config.focalLength*config.resolutionWidth/config.sensorWidth;
    const double fy = config.focalLength*config.resolutionHeight/config.sensorHeight;
    const double maxTheta = config.fieldOfView/2.0*M_PI/180.0;
    const double k[4] = { config.fisheyeDistortion[0], config.fisheyeDistortion[1],
                          config.fisheyeDistortion[2], config.fisheyeDistortion[3] };

    // cube face has same pixel density at its center as the fisheye image at its center,
    // face sees a bit more than 90 degrees, so the linear interpolation works on the face edges
    GLint maxRenderbufferSize, maxViewport[2];
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRenderbufferSize);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxViewport);
    const int maxFaceSize = std::min({ FISHEYE_MAX_FACE_SIZE, static_cast<int>(maxRenderbufferSize),
                                       static_cast<int>(maxViewport[0]), static_cast<int>(maxViewport[1]) });
    const int faceSize = std::max(FISHEYE_MIN_FACE_SIZE,
                                  std::min(maxFaceSize, static_cast<int>(ceil(2.0*std::max(fx, fy)))));
    const float tanHalf = 1.0f + FISHEYE_FACE_MARGIN_PIXELS*2.0f/static_cast<float>(faceSize);

    // faces: direction D and up vector U, right vector R = U x D is the right side of the face image
    const VECTOR3 forward = camera.getDirection();
    const VECTOR3 up = camera.getUpVector();
    const VECTOR3 right = Math3D::Vec3Normalize(Math3D::Vec3Cross(up, forward));
    auto negative = [](const VECTOR3 &v) { VECTOR3 n = { -v.x, -v.y, -v.z }; return n; };
    struct Face {
        VECTOR3 direction, up, right;
        cv::Mat image, depth, distance, surface, hiddenSurfaces, hiddenDistances;
        std::vector<cv::Mat> lights;
    };
    Face faces[6];
    const VECTOR3 faceDirections[6] = { forward, right, negative(right), negative(forward), up, negative(up) };
    const VECTOR3 faceUps[6] = { up, up, up, up, negative(forward), forward };

    Matrix4x4 projection;
    Math3D::MatrixPerspectiveFovLH(&projection, 2.0f*atanf(tanHalf), 1.0f, zNear, zFar);
    const VECTOR3 position = camera.getPosition();
    for (int i=0;i<6;i++) {
        faces[i].direction = faceDirections[i];
        faces[i].up = faceUps[i];
        faces[i].right = Math3D::Vec3Cross(faceUps[i], faceDirections[i]);
        VECTOR3 at;
        at.x = position.x + faceDirections[i].x;
        at.y = position.y + faceDirections[i].y;
        at.z = position.z + faceDirections[i].z;
        Matrix4x4 view;
        Math3D::MatrixLookAtLH(&view, position, at, faceUps[i]);
        if (!renderImage(render, projection, view, position, zNear, zFar, faceSize, faceSize, lightCount,
                         &faces[i].image, &faces[i].depth, &faces[i].distance, &faces[i].surface,
                         &faces[i].hiddenSurfaces, &faces[i].hiddenDistances, &faces[i].lights)) {
            return false;
        }
    }

    cv::Mat result(height, width, CV_8UC3, cv::Scalar(0, 0, 0));
    // distance along the ray for the depth of field
    cv::Mat rayDistance(height, width, CV_32FC1, cv::Scalar(zFar));
    cv::Mat resultDistance(height, width, CV_32FC1, cv::Scalar(DISTANCE_NO_VIEW));
    cv::Mat resultSurface(height, width, CV_32FC4, cv::Scalar(0, 0, 0, 0));
    cv::Mat resultHiddenSurfaces(height, width, CV_32FC4, cv::Scalar(0, 0, 0, 0));
    cv::Mat resultHiddenDistances(height, width, CV_32FC4, cv::Scalar(-1, -1, -1, -1));
    std::vector<cv::Mat> resultLights;
    for (size_t i=0;i<faces[0].lights.size();i++) {
        resultLights.push_back(cv::Mat(height, width, CV_32FC4, cv::Scalar(0, 0, 0, 0)));
    }
    cv::parallel_for_(cv::Range(0, height), [&](const cv::Range &rows) {
        for (int y=rows.start;y<rows.end;y++) {
            for (int x=0;x<width;x++) {
                const double xd = (static_cast<double>(x) - config.principalPointX)/fx;
                const double yd = (static_cast<double>(y) - config.principalPointY)/fy;
                const double thetaD = sqrt(xd*xd + yd*yd);
                // theta from theta_d with Newton's method
                double theta = thetaD;
                bool valid = true;
                for (int iteration=0;iteration<FISHEYE_NEWTON_ITERATIONS;iteration++) {
                    const double theta2 = theta*theta;
                    const double value = theta*(1.0 + theta2*(k[0] + theta2*(k[1] + theta2*(k[2] + theta2*k[3])))) - thetaD;
                    const double derivative = 1.0 + theta2*(3.0*k[0] + theta2*(5.0*k[1] + theta2*(7.0*k[2] + theta2*9.0*k[3])));
                    if (derivative <= 0.0) {
                        valid = false;
                        break;
                    }
                    const double step = value/derivative;
                    theta -= step;
                    if (fabs(step) < 1e-10) {
                        break;
                    }
                }
                if (!valid || theta < 0.0 || theta > maxTheta || theta > M_PI) {
                    continue;
                }
                // ray in camera coordinates (x right, y down, z forward) and in the world
                const double sinTheta = sin(theta);
                const double rayX = thetaD > 0.0 ? sinTheta*xd/thetaD : 0.0;
                const double rayY = thetaD > 0.0 ? sinTheta*yd/thetaD : 0.0;
                const double rayZ = cos(theta);
                VECTOR3 ray;
                ray.x = static_cast<float>(right.x*rayX - up.x*rayY + forward.x*rayZ);
                ray.y = static_cast<float>(right.y*rayX - up.y*rayY + forward.y*rayZ);
                ray.z = static_cast<float>(right.z*rayX - up.z*rayY + forward.z*rayZ);

                int faceIndex = 0;
                float faceDot = -2.0f;
                for (int i=0;i<6;i++) {
                    const float dot = Math3D::Vec3Dot(ray, faces[i].direction);
                    if (dot > faceDot) {
                        faceDot = dot;
                        faceIndex = i;
                    }
                }
                const Face &face = faces[faceIndex];
                const float faceX = Math3D::Vec3Dot(ray, face.right)/faceDot/tanHalf;
                const float faceY = Math3D::Vec3Dot(ray, face.up)/faceDot/tanHalf;
                const float column = (faceX + 1.0f)/2.0f*static_cast<float>(faceSize) - 0.5f;
                const float row = (1.0f - faceY)/2.0f*static_cast<float>(faceSize) - 0.5f;
                result.at<cv::Vec3b>(y, x) = sampleLinear(face.image, column, row);
                // depth of the face is along the face direction, distance is along the ray
                const int depthColumn = std::min(faceSize - 1, std::max(0, static_cast<int>(lroundf(column))));
                const int depthRow = std::min(faceSize - 1, std::max(0, static_cast<int>(lroundf(row))));
                rayDistance.at<float>(y, x) = std::min(zFar, face.depth.at<float>(depthRow, depthColumn)/faceDot);
                resultDistance.at<float>(y, x) = face.distance.at<float>(depthRow, depthColumn);
                resultSurface.at<cv::Vec4f>(y, x) = face.surface.at<cv::Vec4f>(depthRow, depthColumn);
                resultHiddenSurfaces.at<cv::Vec4f>(y, x) = face.hiddenSurfaces.at<cv::Vec4f>(depthRow, depthColumn);
                resultHiddenDistances.at<cv::Vec4f>(y, x) = face.hiddenDistances.at<cv::Vec4f>(depthRow, depthColumn);
                for (size_t i=0;i<resultLights.size();i++) {
                    resultLights[i].at<cv::Vec4f>(y, x) = face.lights[i].at<cv::Vec4f>(depthRow, depthColumn);
                }
            }
        }
    });
    applyDepthOfField(config, rayDistance, &result);
    *image = result;
    *distance = resultDistance;
    *surface = resultSurface;
    *hiddenSurfaces = resultHiddenSurfaces;
    *hiddenDistances = resultHiddenDistances;
    *lights = resultLights;
    return true;
}

/*!
 * \brief CameraImageSaver::sampleLinear
 * \param image BGR image
 * \param column, row position in pixels, pixel centers are at whole numbers
 * \return linearly interpolated color, positions outside of the image use the edge pixels
 */
cv::Vec3b CameraImageSaver::sampleLinear(const cv::Mat &image, float column, float row)
{
    const float x = std::min(static_cast<float>(image.cols - 1), std::max(0.0f, column));
    const float y = std::min(static_cast<float>(image.rows - 1), std::max(0.0f, row));
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, image.cols - 1);
    const int y1 = std::min(y0 + 1, image.rows - 1);
    const float rateX = x - static_cast<float>(x0);
    const float rateY = y - static_cast<float>(y0);
    cv::Vec3b color;
    for (int c=0;c<3;c++) {
        const float top = image.at<cv::Vec3b>(y0, x0)[c]*(1.0f - rateX) + image.at<cv::Vec3b>(y0, x1)[c]*rateX;
        const float bottom = image.at<cv::Vec3b>(y1, x0)[c]*(1.0f - rateX) + image.at<cv::Vec3b>(y1, x1)[c]*rateX;
        color[c] = static_cast<uchar>(lroundf(top*(1.0f - rateY) + bottom*rateY));
    }
    return color;
}

/*!
 * \brief CameraImageSaver::renderImage
 * renders the scene offscreen
 * \param projection projection matrix
 * \param view view matrix
 * \param width, height size of the image in pixels
 * \param image returns BGR image
 * \param depth returns distance from the camera plane in opengl units for every pixel
 * \param distance returns distance from the position in opengl units for every pixel, DISTANCE_SKY for the sky,
 * it is rendered separately to float framebuffer, so it is exact also far away
 * \param surface returns normal toward the position (x/y/z) and surface number (4th value) of every pixel,
 * 0 for the sky (CV_32FC4), it is rendered separately to float framebuffer
 * \param hiddenSurfaces, hiddenDistances return the hidden objects of every pixel (renderHiddenObjects())
 * \param lightCount, lights the spot lights and returns their light at every pixel (renderLights())
 * \return true on success
 */
bool CameraImageSaver::renderImage(const RenderFunction &render, const Matrix4x4 &projection, const Matrix4x4 &view,
                                   const VECTOR3 &position, float zNear, float zFar, int width, int height,
                                   int lightCount, cv::Mat *image, cv::Mat *depth, cv::Mat *distance, cv::Mat *surface,
                                   cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances, std::vector<cv::Mat> *lights)
{
    GLint oldFramebuffer, oldViewport[4], oldPackAlignment;
    GLfloat oldClearColor[4];
    GLuint framebuffer, renderbuffers[4];
    bool success = true;

    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFramebuffer);
    glGetIntegerv(GL_VIEWPORT, oldViewport);
    glGetIntegerv(GL_PACK_ALIGNMENT, &oldPackAlignment);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, oldClearColor);

    glGenFramebuffers(1, &framebuffer);
    glGenRenderbuffers(4, renderbuffers);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffers[0]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffers[1]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffers[2]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_R32F, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, renderbuffers[3]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA32F, width, height);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffers[0]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, renderbuffers[1]);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        TG_ERROR_LOG("Cannot create framebuffer", std::to_string(width) + "x" + std::to_string(height));
        success = false;
    } else {
        glViewport(0, 0, width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        render(projection, view, nullptr, false);

        cv::Mat flippedImage(height, width, CV_8UC3);
        cv::Mat flippedDepth(height, width, CV_32FC1);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_BGR, GL_UNSIGNED_BYTE, flippedImage.data);
        glReadPixels(0, 0, width, height, GL_DEPTH_COMPONENT, GL_FLOAT, flippedDepth.data);
        // opengl rows start from the bottom
        cv::flip(flippedImage, *image, 0);
        cv::flip(flippedDepth, *depth, 0);

        // depth buffer to distance, projection gives z/w = a + b/z and depth buffer is (z/w + 1)/2
        const float a = zFar/(zFar - zNear);
        const float b = -zNear*zFar/(zFar - zNear);
        depth->forEach<float>([a, b, zFar](float &value, const int *) {
            const float ndc = value*2.0f - 1.0f;
            value = ndc >= 1.0f ? zFar : b/(ndc - a);
        });

        // distance pass to float color buffer, pixels without objects are sky
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffers[2]);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            TG_ERROR_LOG("Cannot create distance framebuffer", std::to_string(width) + "x" + std::to_string(height));
            success = false;
        } else {
            // distances are larger than 1.0, so colors must not be clamped
            GLint oldClampFragmentColor, oldClampReadColor;
            glGetIntegerv(GL_CLAMP_FRAGMENT_COLOR, &oldClampFragmentColor);
            glGetIntegerv(GL_CLAMP_READ_COLOR, &oldClampReadColor);
            glClampColor(GL_CLAMP_FRAGMENT_COLOR, GL_FALSE);
            glClampColor(GL_CLAMP_READ_COLOR, GL_FALSE);
            glClearColor(DISTANCE_SKY, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            render(projection, view, &position, false);
            cv::Mat flippedDistance(height, width, CV_32FC1);
            glReadPixels(0, 0, width, height, GL_RED, GL_FLOAT, flippedDistance.data);
            cv::flip(flippedDistance, *distance, 0);

            // surface pass to float color buffer, normals are -1..1, pixels without objects are surface 0,
            // alpha is the surface number, so blending must not mix it into the colors
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffers[3]);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                TG_ERROR_LOG("Cannot create surface framebuffer", std::to_string(width) + "x" + std::to_string(height));
                success = false;
            } else {
                const GLboolean oldBlend = glIsEnabled(GL_BLEND);
                glDisable(GL_BLEND);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                render(projection, view, &position, true);
                cv::Mat flippedSurface(height, width, CV_32FC4);
                glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, flippedSurface.data);
                cv::flip(flippedSurface, *surface, 0);
                if (!renderHiddenObjects(render, projection, view, position, width, height, flippedSurface,
                                         framebuffer, renderbuffers[2], renderbuffers[3], hiddenSurfaces,
                                         hiddenDistances)) {
                    success = false;
                }
                if (!renderLights(render, projection, view, position, width, height, lightCount, renderbuffers[3],
                                  lights)) {
                    success = false;
                }
                if (oldBlend) {
                    glEnable(GL_BLEND);
                }
            }
            glClampColor(GL_CLAMP_FRAGMENT_COLOR, static_cast<GLenum>(oldClampFragmentColor));
            glClampColor(GL_CLAMP_READ_COLOR, static_cast<GLenum>(oldClampReadColor));
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(oldFramebuffer));
    glDeleteFramebuffers(1, &framebuffer);
    glDeleteRenderbuffers(4, renderbuffers);
    glViewport(oldViewport[0], oldViewport[1], oldViewport[2], oldViewport[3]);
    glPixelStorei(GL_PACK_ALIGNMENT, oldPackAlignment);
    glClearColor(oldClearColor[0], oldClearColor[1], oldClearColor[2], oldClearColor[3]);
    return success;
}


/*!
 * \brief CameraImageSaver::renderHiddenObjects
 * finds the objects behind the visible surface of every pixel (depth peeling by the surface numbers): every layer
 * renders the distance and the surface passes again, the shader discards the floor and the surfaces that the pixel
 * already has (the visible surface and the hidden objects of the earlier layers, the peel texture), so the nearest
 * fragment is where the ray of the pixel enters the next object behind the visible surface. The framebuffer of
 * renderImage() is bound, the float colors are not clamped and blending is off.
 * \param flippedSurface the surface pass of the visible surfaces as read (rows from the bottom, CV_32FC4)
 * \param distanceBuffer, surfaceBuffer float renderbuffers of the distance and surface passes
 * \param hiddenSurfaces returns the surface numbers of the HIDDEN_OBJECT_LAYERS hidden objects of every pixel (CV_32FC4,
 * nearest first, 0 for none)
 * \param hiddenDistances returns their distances from the position (opengl units, -1 for none)
 * \return true on success
 */
bool CameraImageSaver::renderHiddenObjects(const RenderFunction &render, const Matrix4x4 &projection, const Matrix4x4 &view,
                                           const VECTOR3 &position, int width, int height, const cv::Mat &flippedSurface,
                                           GLuint framebuffer, GLuint distanceBuffer, GLuint surfaceBuffer,
                                           cv::Mat *hiddenSurfaces, cv::Mat *hiddenDistances)
{
    // surfaces that the next layer discards: the visible one and the hidden ones found so far, -1 for none
    cv::Mat taken(height, width, CV_32FC4, cv::Scalar(-1, -1, -1, -1));
    cv::Mat flippedHiddenSurfaces(height, width, CV_32FC4, cv::Scalar(0, 0, 0, 0));
    cv::Mat flippedHiddenDistances(height, width, CV_32FC4, cv::Scalar(-1, -1, -1, -1));
    for (int y=0;y<height;y++) {
        for (int x=0;x<width;x++) {
            taken.at<cv::Vec4f>(y, x)[0] = flippedSurface.at<cv::Vec4f>(y, x)[3];
        }
    }
    GLint program = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    const GLint peelActive = glGetUniformLocation(static_cast<GLuint>(program), "peelActive");
    const GLint peelSurfaces = glGetUniformLocation(static_cast<GLuint>(program), "peelSurfaces");
    const GLint peelTexel = glGetUniformLocation(static_cast<GLuint>(program), "peelTexel");
    if (peelActive < 0 || peelSurfaces < 0 || peelTexel < 0) {
        TG_ERROR_LOG("The shader has no peel pass for the hidden objects");
        return false;
    }
    GLuint texture;
    glGenTextures(1, &texture);
    glActiveTexture(GL_TEXTURE0 + PEEL_TEXTURE_UNIT);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glActiveTexture(GL_TEXTURE0);
    bool success = true;
    cv::Mat layerDistance(height, width, CV_32FC1), layerSurface(height, width, CV_32FC4);
    for (int layer=0;layer<HIDDEN_OBJECT_LAYERS && success;layer++) {
        glActiveTexture(GL_TEXTURE0 + PEEL_TEXTURE_UNIT);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0, GL_RGBA, GL_FLOAT, taken.data);
        glActiveTexture(GL_TEXTURE0);
        glUseProgram(static_cast<GLuint>(program));
        glUniform1f(peelActive, 1.0f);
        glUniform1i(peelSurfaces, PEEL_TEXTURE_UNIT);
        glUniform2f(peelTexel, 1.0f/static_cast<float>(width), 1.0f/static_cast<float>(height));

        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, distanceBuffer);
        glClearColor(-1.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        render(projection, view, &position, false);
        glReadPixels(0, 0, width, height, GL_RED, GL_FLOAT, layerDistance.data);

        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, surfaceBuffer);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        render(projection, view, &position, true);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, layerSurface.data);
        if (glGetError() != GL_NO_ERROR) {
            TG_ERROR_LOG("Rendering the hidden objects failed");
            success = false;
        }
        bool any = false;
        for (int y=0;y<height;y++) {
            for (int x=0;x<width;x++) {
                const float number = layerSurface.at<cv::Vec4f>(y, x)[3];
                if (lroundf(number) < SURFACE_FIRST_OBJECT_NUMBER) {
                    continue;
                }
                any = true;
                flippedHiddenSurfaces.at<cv::Vec4f>(y, x)[layer] = number;
                flippedHiddenDistances.at<cv::Vec4f>(y, x)[layer] = layerDistance.at<float>(y, x);
                if (layer + 1 < HIDDEN_OBJECT_LAYERS) {
                    taken.at<cv::Vec4f>(y, x)[layer + 1] = number;
                }
            }
        }
        if (!any) {
            // no pixel has more hidden objects
            break;
        }
    }
    glUseProgram(static_cast<GLuint>(program));
    glUniform1f(peelActive, 0.0f);
    glActiveTexture(GL_TEXTURE0 + PEEL_TEXTURE_UNIT);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glDeleteTextures(1, &texture);
    // the renderbuffers of renderImage() are attached as before
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, surfaceBuffer);
    (void)framebuffer;
    cv::flip(flippedHiddenSurfaces, *hiddenSurfaces, 0);
    cv::flip(flippedHiddenDistances, *hiddenDistances, 0);
    return success;
}

/*!
 * \brief CameraImageSaver::renderLights
 * renders the light of the spot lights at every pixel: the distance pass again with lightPass of the shader, so the
 * same surfaces as the distance and the surface passes are drawn. Every group of LIGHT_PASS_LIGHTS spot lights has two
 * passes: the light without the shadows (lightPass 1.0) and the light that the pixel gets (lightPass 2.0). The
 * framebuffer of renderImage() is bound, the float colors are not clamped and blending is off.
 * \param lightCount count of the spot lights (at most LIGHT_PASS_LIGHTS*LIGHT_PASS_GROUPS)
 * \param surfaceBuffer the float RGBA renderbuffer of the surface pass
 * \param lights returns 2*LIGHT_PASS_GROUPS images (CV_32FC4, rows from the top): of every group the light without the
 * shadows and the light that the pixel gets of its spot lights (0 for the pixels without them)
 * \return true on success
 */
bool CameraImageSaver::renderLights(const RenderFunction &render, const Matrix4x4 &projection, const Matrix4x4 &view,
                                    const VECTOR3 &position, int width, int height, int lightCount, GLuint surfaceBuffer,
                                    std::vector<cv::Mat> *lights)
{
    lights->clear();
    for (int i=0;i<2*LIGHT_PASS_GROUPS;i++) {
        lights->push_back(cv::Mat(height, width, CV_32FC4, cv::Scalar(0, 0, 0, 0)));
    }
    GLint program = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    const GLint lightPass = glGetUniformLocation(static_cast<GLuint>(program), "lightPass");
    const GLint lightPassFirst = glGetUniformLocation(static_cast<GLuint>(program), "lightPassFirst");
    if (lightPass < 0 || lightPassFirst < 0) {
        TG_ERROR_LOG("The shader has no light pass");
        return false;
    }
    bool success = true;
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, surfaceBuffer);
    cv::Mat flipped(height, width, CV_32FC4);
    for (int group=0;group<LIGHT_PASS_GROUPS && group*LIGHT_PASS_LIGHTS < lightCount;group++) {
        for (int kind=0;kind<2;kind++) {
            glUseProgram(static_cast<GLuint>(program));
            glUniform1f(lightPass, kind == 0 ? 1.0f : 2.0f);
            glUniform1i(lightPassFirst, group*LIGHT_PASS_LIGHTS);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            render(projection, view, &position, false);
            glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, flipped.data);
            cv::flip(flipped, (*lights)[static_cast<size_t>(2*group + kind)], 0);
        }
    }
    if (glGetError() != GL_NO_ERROR) {
        TG_ERROR_LOG("Rendering the light of the pixels failed");
        success = false;
    }
    glUseProgram(static_cast<GLuint>(program));
    glUniform1f(lightPass, 0.0f);
    return success;
}

/*!
 * \brief CameraImageSaver::applyDepthOfField
 * blurs the image by the circle of confusion of the thin lens:
 * diameter on the sensor = focalLength^2/(aperture*(focusDistance - focalLength)) * |distance - focusDistance|/distance.
 * Image is blurred with disc kernels of some radiuses and every pixel is interpolated
 * from the two closest radiuses.
 * \param config aperture, focus distance, focal length and sensor size
 * \param depth distance of every pixel in opengl units
 * \param image image to blur
 */
void CameraImageSaver::applyDepthOfField(const CameraObjectConfig &config, const cv::Mat &depth, cv::Mat *image)
{
    const float focalLength = config.focalLength;
    const float focusDistance = config.focusDistance*MM_TO_OPENGL_UNIT;
    if (config.aperture <= 0.0f || focusDistance <= focalLength) {
        return;
    }
    const float pixelsPerMm = config.resolutionWidth/config.sensorWidth;
    const float maxDiameter = focalLength*focalLength/(config.aperture*(focusDistance - focalLength))*pixelsPerMm;
    cv::Mat radius(depth.size(), CV_32FC1);
    double maxRadius;

    for (int y=0;y<depth.rows;y++) {
        for (int x=0;x<depth.cols;x++) {
            const float distance = depth.at<float>(y, x)*MM_TO_OPENGL_UNIT;
            radius.at<float>(y, x) = std::min(maxDiameter*fabsf(distance - focusDistance)/distance/2.0f,
                                              DEPTH_OF_FIELD_MAX_RADIUS);
        }
    }
    cv::minMaxLoc(radius, nullptr, &maxRadius);
    if (maxRadius < 0.5) {
        // less than a pixel, image is sharp
        return;
    }

    const int levelCount = std::min(DEPTH_OF_FIELD_MAX_LEVELS, static_cast<int>(ceil(maxRadius)));
    std::vector<cv::Mat> listBlurred;
    cv::Mat source;
    image->convertTo(source, CV_32FC3);
    for (int level=0;level<=levelCount;level++) {
        const float levelRadius = static_cast<float>(maxRadius)*static_cast<float>(level)/static_cast<float>(levelCount);
        if (levelRadius < 0.5f) {
            listBlurred.push_back(source);
            continue;
        }
        // disc with smooth edge
        const int half = static_cast<int>(ceilf(levelRadius));
        cv::Mat kernel(2*half + 1, 2*half + 1, CV_32FC1);
        for (int y=-half;y<=half;y++) {
            for (int x=-half;x<=half;x++) {
                const float distance = sqrtf(static_cast<float>(x*x + y*y));
                kernel.at<float>(y + half, x + half) = std::max(0.0f, std::min(1.0f, levelRadius + 0.5f - distance));
            }
        }
        kernel /= cv::sum(kernel)[0];
        cv::Mat blurred;
        cv::filter2D(source, blurred, -1, kernel, cv::Point(-1, -1), 0, cv::BORDER_REPLICATE);
        listBlurred.push_back(blurred);
    }

    cv::Mat result(source.size(), CV_32FC3);
    for (int y=0;y<result.rows;y++) {
        for (int x=0;x<result.cols;x++) {
            const float levelPosition = radius.at<float>(y, x)/static_cast<float>(maxRadius)*static_cast<float>(levelCount);
            const int level0 = std::min(static_cast<int>(levelPosition), levelCount);
            const int level1 = std::min(level0 + 1, levelCount);
            const float rate = levelPosition - static_cast<float>(level0);
            result.at<cv::Vec3f>(y, x) = listBlurred[static_cast<size_t>(level0)].at<cv::Vec3f>(y, x)*(1.0f - rate)
                                       + listBlurred[static_cast<size_t>(level1)].at<cv::Vec3f>(y, x)*rate;
        }
    }
    result.convertTo(*image, CV_8UC3);
}

/*!
 * \brief CameraImageSaver::getUndistortCriteria
 * \return termination criteria of undistortPoints
 */
cv::TermCriteria CameraImageSaver::getUndistortCriteria()
{
    return cv::TermCriteria(cv::TermCriteria::COUNT + cv::TermCriteria::EPS,
                            DISTORTION_MAX_ITERATIONS, DISTORTION_EPSILON_PIXELS);
}

/*!
 * \brief CameraImageSaver::getDistortedArea
 * finds the area of the undistorted image the distorted image uses
 * \return area in image pixels, at least the image itself
 */
cv::Rect CameraImageSaver::getDistortedArea(const cv::Mat &cameraMatrix, const cv::Mat &distortion, int width, int height)
{
    std::vector<cv::Point2f> edgePoints, undistortedPoints;
    for (int i=0;i<=DISTORTION_EDGE_POINTS;i++) {
        const float rate = static_cast<float>(i)/static_cast<float>(DISTORTION_EDGE_POINTS);
        const float x = rate*static_cast<float>(width - 1);
        const float y = rate*static_cast<float>(height - 1);
        edgePoints.push_back(cv::Point2f(x, 0.0f));
        edgePoints.push_back(cv::Point2f(x, static_cast<float>(height - 1)));
        edgePoints.push_back(cv::Point2f(0.0f, y));
        edgePoints.push_back(cv::Point2f(static_cast<float>(width - 1), y));
    }
    cv::undistortPoints(edgePoints, undistortedPoints, cameraMatrix, distortion, cv::noArray(), cameraMatrix,
                        getUndistortCriteria());

    float left = 0.0f, top = 0.0f;
    float right = static_cast<float>(width - 1), bottom = static_cast<float>(height - 1);
    for (const cv::Point2f &point : undistortedPoints) {
        left = std::min(left, point.x);
        top = std::min(top, point.y);
        right = std::max(right, point.x);
        bottom = std::max(bottom, point.y);
    }
    // limit the size by the image size and by the largest framebuffer
    GLint maxRenderbufferSize, maxViewport[2];
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRenderbufferSize);
    glGetIntegerv(GL_MAX_VIEWPORT_DIMS, maxViewport);
    const float maxWidth = static_cast<float>(std::min({ DISTORTION_MAX_AREA_RATE*width, maxRenderbufferSize, maxViewport[0] }));
    const float maxHeight = static_cast<float>(std::min({ DISTORTION_MAX_AREA_RATE*height, maxRenderbufferSize, maxViewport[1] }));
    const float centerX = static_cast<float>(width - 1)/2.0f;
    const float centerY = static_cast<float>(height - 1)/2.0f;
    left = std::max(left, centerX - maxWidth/2.0f + 1.0f);
    right = std::min(right, centerX + maxWidth/2.0f - 1.0f);
    top = std::max(top, centerY - maxHeight/2.0f + 1.0f);
    bottom = std::min(bottom, centerY + maxHeight/2.0f - 1.0f);

    // one pixel more on every side for the linear interpolation
    const int x0 = static_cast<int>(floorf(left)) - 1;
    const int y0 = static_cast<int>(floorf(top)) - 1;
    const int x1 = static_cast<int>(ceilf(right)) + 1;
    const int y1 = static_cast<int>(ceilf(bottom)) + 1;
    return cv::Rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}
