/*!
 * \file
 * \brief file main.cpp
 *
 * Main of opengl example via glfw
 *
 * Copyright of Timo Hannukkala. All rights reserved.
 *
 * \author Timo Hannukkala <timo.hannukkala@hotmail.com>
 */

#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <application/tg_application.h>
#include <string>
#include "mainwindow.h"
#include "scene/model_mesh.h"
#include "headless_renderer.h"
#include "scene/car_mesh.h"
#include "scene/human_mesh.h"
#include <cstdint>
#include <vector>

#define OBJECTS_FILE_ARGUMENT   "--objectsFile="
#define CAMERAS_VISIBLE_ARGUMENT    "--camerasVisible="
#define CONVERT_MODEL_ARGUMENT      "--convertModel="
#define OUTPUT_ARGUMENT             "--output="
#define GPU_ARGUMENT                "--gpu="
#define WRITE_MODEL_SHAPES_ARGUMENT "--writeModelShapes="

static TgApplication m_application;

TgApplication *getApplication()
{
    return &m_application;
}
/*!
 * \brief writeModelShapes
 * writes the shapes of the generated cars and people (buildCarMesh(), buildHumanMesh()) normalized to their boxes for
 * the model loss of prj-camera-image-learner (--modelLoss): every vertex is divided by the size of the box, so x, y, z
 * are -0.5..0.5 (x the width, y the height up, z the length or depth, the front toward +z). The meshes are made in the
 * realistic sizes of the README, the cars and the people of other sizes are scaled into their boxes. File (little
 * endian): "MSHP", uint32 version 1, uint32 count of the shapes (6), then of every shape (sedan, SUV, sports car, man,
 * woman, child) the int32 class of the learner (pixel_label.h, 2..7), the int32 count of the triangles and 9 floats
 * of every triangle.
 * \return 0 on success
 */
static int writeModelShapes(const std::string &fileName)
{
    struct Shape {
        bool car;
        CarType carType;
        HumanType humanType;
        float size[3];
    };
    const Shape shapes[6] = {
        { true, CarType::Sedan, HumanType::Man, { 2000.0f, 1450.0f, 4600.0f } },
        { true, CarType::Suv, HumanType::Man, { 2100.0f, 1750.0f, 4700.0f } },
        { true, CarType::Sport, HumanType::Man, { 2050.0f, 1250.0f, 4400.0f } },
        { false, CarType::Sedan, HumanType::Man, { 560.0f, 1800.0f, 310.0f } },
        { false, CarType::Sedan, HumanType::Woman, { 490.0f, 1650.0f, 300.0f } },
        { false, CarType::Sedan, HumanType::Child, { 360.0f, 1200.0f, 215.0f } },
    };
    FILE *file = fopen(fileName.c_str(), "wb");
    if (!file) {
        fprintf(stderr, "Cannot write %s\n", fileName.c_str());
        return 1;
    }
    const uint32_t header[3] = { 0x5048534du, 1u, 6u };    // "MSHP" in little endian
    bool ok = fwrite(header, sizeof(header), 1, file) == 1;
    for (int t=0;t<6 && ok;t++) {
        const Shape &shape = shapes[t];
        std::vector<MeshVertex> paint, detail;
        if (shape.car) {
            buildCarMesh(shape.carType, shape.size[0], shape.size[1], shape.size[2], paint, detail);
        } else {
            buildHumanMesh(shape.humanType, shape.size[0], shape.size[1], shape.size[2], paint, detail);
        }
        std::vector<float> values;
        for (const std::vector<MeshVertex> *list : { &paint, &detail }) {
            for (const MeshVertex &vertex : *list) {
                for (int k=0;k<3;k++) {
                    values.push_back(vertex.position[k]/shape.size[k]);
                }
            }
        }
        const int32_t numbers[2] = { 2 + t, static_cast<int32_t>(values.size()/9) };
        ok = fwrite(numbers, sizeof(numbers), 1, file) == 1
             && fwrite(values.data(), sizeof(float), values.size(), file) == values.size();
        printf("Shape of class %d: %d triangles\n", numbers[0], numbers[1]);
    }
    if (fclose(file) != 0 || !ok) {
        fprintf(stderr, "Writing %s failed\n", fileName.c_str());
        return 1;
    }
    return 0;
}

/*!
 * \brief main
 * \param argc
 * \param argv --takePictures saves the pictures of the cameras like the key s and exits,
 * --objectsFile=<objects file> uses the objects file instead of objectsFile of general.ini,
 * --camerasVisible=<0 or 1> is used instead of camerasVisible of general.ini,
 * --silent does not show the window and does not use X (the OpenGL context is made with EGL on the GPU, also on a
 * computer without X), only together with --takePictures,
 * --gpu=<part of the GPU name> the GPU of --silent, for example --gpu=4060, default: the first GPU,
 * --convertModel=<model file> --output=<.own_obj file> writes the model (obj... read with assimp and the materials of
 * its material file) as an .own_obj file and exits (no window)
 * --writeModelShapes=<file> writes the shapes of the generated cars and people for the model loss of the learner
 * (writeModelShapes()) and exits (no window)
 * \return
 */
int main(int argc , char *argv[])
{
    bool takePictures = false;
    bool silent = false;
    std::string objectsFile;
    // -1: camerasVisible of general.ini is used
    int camerasVisible = -1;
    std::string convertModel, output, gpu, modelShapes;
    for (int i=1;i<argc;i++) {
        if (strcmp(argv[i], "--takePictures") == 0) {
            takePictures = true;
        } else if (strcmp(argv[i], "--silent") == 0) {
            silent = true;
        } else if (strncmp(argv[i], OBJECTS_FILE_ARGUMENT, strlen(OBJECTS_FILE_ARGUMENT)) == 0
                   && argv[i][strlen(OBJECTS_FILE_ARGUMENT)] != '\0') {
            objectsFile = argv[i] + strlen(OBJECTS_FILE_ARGUMENT);
        } else if (strncmp(argv[i], CONVERT_MODEL_ARGUMENT, strlen(CONVERT_MODEL_ARGUMENT)) == 0) {
            convertModel = argv[i] + strlen(CONVERT_MODEL_ARGUMENT);
        } else if (strncmp(argv[i], OUTPUT_ARGUMENT, strlen(OUTPUT_ARGUMENT)) == 0) {
            output = argv[i] + strlen(OUTPUT_ARGUMENT);
        } else if (strncmp(argv[i], GPU_ARGUMENT, strlen(GPU_ARGUMENT)) == 0 && argv[i][strlen(GPU_ARGUMENT)] != '\0') {
            gpu = argv[i] + strlen(GPU_ARGUMENT);
        } else if (strncmp(argv[i], WRITE_MODEL_SHAPES_ARGUMENT, strlen(WRITE_MODEL_SHAPES_ARGUMENT)) == 0
                   && argv[i][strlen(WRITE_MODEL_SHAPES_ARGUMENT)] != '\0') {
            modelShapes = argv[i] + strlen(WRITE_MODEL_SHAPES_ARGUMENT);
        } else if (strcmp(argv[i], CAMERAS_VISIBLE_ARGUMENT "0") == 0) {
            camerasVisible = 0;
        } else if (strcmp(argv[i], CAMERAS_VISIBLE_ARGUMENT "1") == 0) {
            camerasVisible = 1;
        } else {
            fprintf(stderr, "Unknown argument %s, usage: prj-camera-image-creator [--takePictures [--silent [--gpu=<part of the GPU name>]]] [--objectsFile=<objects file>] [--camerasVisible=<0 or 1>]\n"
                    "       prj-camera-image-creator --convertModel=<model file> --output=<.own_obj file>\n"
                    "       prj-camera-image-creator --writeModelShapes=<file>\n", argv[i]);
            return 1;
        }
    }
    if (!modelShapes.empty()) {
        return writeModelShapes(modelShapes);
    }
    if (!convertModel.empty() || !output.empty()) {
        if (convertModel.empty() || output.empty()) {
            fprintf(stderr, "--convertModel and --output must be given together\n");
            return 1;
        }
        return ModelMesh::convert(convertModel, output);
    }
    if (silent && !takePictures) {
        // hidden window gets no keys, so the program could not be closed
        fprintf(stderr, "--silent can be used only together with --takePictures\n");
        return 1;
    }
    if (!gpu.empty() && !silent) {
        fprintf(stderr, "--gpu can be used only together with --takePictures --silent\n");
        return 1;
    }
    if (silent) {
        // the pictures are rendered into own framebuffers, so no window and no X are needed for them
        return HeadlessRenderer::takePictures(objectsFile, camerasVisible, gpu);
    }
    static MainWindow m_mainwindow(1920, 1080, takePictures, objectsFile, camerasVisible);
    const int result = m_application.exec();
    return m_mainwindow.picturesFailed() ? 1 : result;
}
