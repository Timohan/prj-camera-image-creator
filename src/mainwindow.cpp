#include "mainwindow.h"
#include <iostream>
#include "global_log.h"

// labels at the top left corner: the picked pixel (same as in prj-camera-image-viewer), the hidden areas and
// the cameras
#define LABEL_MARGIN                10
#define LABEL_HEIGHT                36
#define LABEL_FONT_SIZE             20
#define PIXEL_LABEL_WIDTH           820
#define HIDDEN_LABEL_WIDTH          320
#define CAMERAS_LABEL_WIDTH         260
// sub-surface of the picked pixel and its geometry below the other labels
#define SUB_SURFACE_LABEL_WIDTH     1900
#define GEOMETRY_FONT_SIZE          17
#define LABEL_BACKGROUND_COLOR      30, 80, 200, 255
#define LABEL_TEXT_COLOR            255, 255, 255
#define PIXEL_LABEL_START_TEXT      "Click a pixel"

MainWindow::MainWindow(int width, int height, bool takePictures, const std::string &objectsFile, int camerasVisible)
    : TgMainWindow(width, height, "prj-camera-image-creator"),
    m_baseScene(objectsFile, camerasVisible),
    m_mouseCapture(this),
    m_cameraKeyListener(this),
    m_pixelBackground(this, LABEL_MARGIN, LABEL_MARGIN, PIXEL_LABEL_WIDTH, LABEL_HEIGHT, LABEL_BACKGROUND_COLOR),
    m_pixelText(&m_pixelBackground, PIXEL_LABEL_START_TEXT, "", LABEL_FONT_SIZE, LABEL_TEXT_COLOR),
    m_hiddenBackground(this, 2*LABEL_MARGIN + PIXEL_LABEL_WIDTH, LABEL_MARGIN, HIDDEN_LABEL_WIDTH, LABEL_HEIGHT,
                       LABEL_BACKGROUND_COLOR),
    m_hiddenText(&m_hiddenBackground, "", "", LABEL_FONT_SIZE, LABEL_TEXT_COLOR),
    m_camerasBackground(this, 3*LABEL_MARGIN + PIXEL_LABEL_WIDTH + HIDDEN_LABEL_WIDTH, LABEL_MARGIN, CAMERAS_LABEL_WIDTH,
                        LABEL_HEIGHT, LABEL_BACKGROUND_COLOR),
    m_camerasText(&m_camerasBackground, "", "", LABEL_FONT_SIZE, LABEL_TEXT_COLOR),
    m_subSurfaceBackground(this, LABEL_MARGIN, 2*LABEL_MARGIN + LABEL_HEIGHT, SUB_SURFACE_LABEL_WIDTH, LABEL_HEIGHT,
                           LABEL_BACKGROUND_COLOR),
    m_subSurfaceText(&m_subSurfaceBackground, "", "", LABEL_FONT_SIZE, LABEL_TEXT_COLOR),
    m_geometryBackground1(this, LABEL_MARGIN, 3*LABEL_MARGIN + 2*LABEL_HEIGHT, SUB_SURFACE_LABEL_WIDTH, LABEL_HEIGHT,
                          LABEL_BACKGROUND_COLOR),
    m_geometryText1(&m_geometryBackground1, "", "", GEOMETRY_FONT_SIZE, LABEL_TEXT_COLOR),
    m_geometryBackground2(this, LABEL_MARGIN, 4*LABEL_MARGIN + 3*LABEL_HEIGHT, SUB_SURFACE_LABEL_WIDTH, LABEL_HEIGHT,
                          LABEL_BACKGROUND_COLOR),
    m_geometryText2(&m_geometryBackground2, "", "", GEOMETRY_FONT_SIZE, LABEL_TEXT_COLOR),
    m_takePictures(takePictures),
    m_picturesRequested(false),
    m_picturesFailed(false)
{
    m_pixelText.setHorizontalAlign(TgTextfieldHorizontalAlign::AlignCenterH);
    m_pixelText.setVerticalAlign(TgTextfieldVerticalAlign::AlignCenterV);
    m_hiddenText.setHorizontalAlign(TgTextfieldHorizontalAlign::AlignCenterH);
    m_hiddenText.setVerticalAlign(TgTextfieldVerticalAlign::AlignCenterV);
    updateHiddenText();
    m_camerasText.setHorizontalAlign(TgTextfieldHorizontalAlign::AlignCenterH);
    m_camerasText.setVerticalAlign(TgTextfieldVerticalAlign::AlignCenterV);
    updateCamerasText();
    for (TgTextfield *text : { &m_subSurfaceText, &m_geometryText1, &m_geometryText2 }) {
        text->setHorizontalAlign(TgTextfieldHorizontalAlign::AlignCenterH);
        text->setVerticalAlign(TgTextfieldVerticalAlign::AlignCenterV);
    }
    updateSubSurfaceText();
    m_mouseCapture.connectOnMouseClicked([this](TgMouseType button, float x, float y, const void *) {
        if (button == TgMouseType::ButtonLeft) {
            m_baseScene.pick(x, y);
            requestRender();
        }
    });
    m_cameraKeyListener.connectOnCameraSelected([this](int index) {
        m_baseScene.moveToCamera(index);
    });
    m_cameraKeyListener.connectOnToggleDirectionLine([this]() {
        m_baseScene.toggleDirectionLine();
    });
    m_cameraKeyListener.connectOnToggleCameraObjects([this]() {
        m_baseScene.toggleCameraObjects();
        updateCamerasText();
    });
    m_cameraKeyListener.connectOnSaveImages([this](bool withData) {
        m_baseScene.requestSaveImages(withData);
    });
    m_cameraKeyListener.connectOnToggleHideUnseen([this]() {
        m_baseScene.toggleHideUnseen();
        updateHiddenText();
    });
    m_cameraKeyListener.connectOnTurnStart([this](int direction) {
        m_baseScene.startTurn(direction);
    });
    m_cameraKeyListener.connectOnTurnStop([this](int direction) {
        m_baseScene.stopTurn(direction);
    });
    m_cameraKeyListener.connectOnPitchStart([this](int direction) {
        m_baseScene.startPitch(direction);
    });
    m_cameraKeyListener.connectOnPitchStop([this](int direction) {
        m_baseScene.stopPitch(direction);
    });
    m_cameraKeyListener.connectOnMove([this](float steps) {
        m_baseScene.moveCamera(steps);
    });
}

/*!
 * \brief MainWindow::picturesFailed
 * \return true if --takePictures took no pictures because the scene was not loaded completely
 */
bool MainWindow::picturesFailed() const
{
    return m_picturesFailed;
}

int MainWindow::initCustomShader()
{
    return m_baseScene.initCustomShader();
}

void MainWindow::customBeforeRender()
{
    if (m_takePictures && !m_picturesRequested) {
        m_picturesRequested = true;
        if (!m_baseScene.isLoaded()) {
            // pictures without the missing objects would be wrong training data
            TG_ERROR_LOG("The scene is not loaded completely (see the errors above), no pictures are taken");
            m_picturesFailed = true;
            exit();
            return;
        }
        m_baseScene.requestSaveImages();
        requestRender();
    }
    if (m_baseScene.updateTurn()) {
        // renders continuously while turning, otherwise next frame waits for events
        requestRender();
    }
}

void MainWindow::customRender()
{
    m_baseScene.customRender(getWidth(), getHeight());
    if (m_baseScene.takePicked()) {
        m_pixelText.setText(m_baseScene.getPickedText().c_str());
        updateSubSurfaceText();
        requestRender();
    }
    if (m_takePictures && m_picturesRequested) {
        // the pictures were saved by the render above
        exit();
    }
}

void MainWindow::updateHiddenText()
{
    switch (m_baseScene.getHiddenAreas()) {
    case BaseScene::HiddenAreas::Black:
        m_hiddenText.setText("Hidden areas: black");
        break;
    case BaseScene::HiddenAreas::KnownObjectsShown:
        m_hiddenText.setText("Hidden areas: known objects");
        break;
    default:
        m_hiddenText.setText("Hidden areas: shown");
        break;
    }
}

void MainWindow::updateCamerasText()
{
    m_camerasText.setText(m_baseScene.getCameraObjectsVisible() ? "Cameras: shown" : "Cameras: hidden");
}

/*!
 * \brief MainWindow::updateSubSurfaceText
 * shows the sub-surface of the picked pixel and its geometry: the first part of the geometry (center, normal or axis)
 * on the first row, the rest (corners, where the visible part begins and ends, the floor cut) on the second row
 */
void MainWindow::updateSubSurfaceText()
{
    const std::string text = m_baseScene.getPickedSubSurfaceText();
    const std::string geometry = m_baseScene.getPickedSubSurfaceGeometry();
    const size_t split = geometry.find("; ");
    const std::string first = geometry.substr(0, split);
    const std::string second = split == std::string::npos ? std::string() : geometry.substr(split + 2);
    m_subSurfaceText.setText(text.c_str());
    m_geometryText1.setText(first.c_str());
    m_geometryText2.setText(second.c_str());
    m_subSurfaceBackground.setVisible(!text.empty());
    m_geometryBackground1.setVisible(!first.empty());
    m_geometryBackground2.setVisible(!second.empty());
}
