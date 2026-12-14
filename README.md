# prj-camera-image-creator
Camera image creator

# prj-tg-ui-lib requirement
The window, the labels and the keyboard and mouse input are from prj-tg-ui-lib
(https://github.com/Timohan/prj-tg-ui-lib.git), it needs prj-ttf-reader (https://github.com/Timohan/prj-ttf-reader)
and the packages libglew-dev, libpng-dev, libglfw3-dev, make and build-essential, the creator needs also
libassimp-dev (the model files of Car_Audi_R8):

    sudo apt install libglew-dev libpng-dev libglfw3-dev libegl-dev make build-essential libassimp-dev
    git clone https://github.com/Timohan/prj-ttf-reader.git
    (build and install prj-ttf-reader as told in its README)
    git clone https://github.com/Timohan/prj-tg-ui-lib.git
    cd prj-tg-ui-lib/lib
    make
    sudo make install

test: pkg-config --modversion prj-tg-ui-lib

# OpenCV requirement
git clone https://github.com/opencv/opencv.git
git clone https://github.com/opencv/opencv_contrib.git

git checkout 4.9.0 on both

cd opencv
mkdir build && cd build

cmake -D CMAKE_BUILD_TYPE=RELEASE \
      -D CMAKE_INSTALL_PREFIX=/usr/local \
      -D WITH_QT=ON \
      -D WITH_OPENGL=ON \
      -D OPENCV_GENERATE_PKGCONFIG=ON \
      -D OPENCV_EXTRA_MODULES_PATH=../../opencv_contrib/modules \
      ..

make
sudo make install
sudo ldconfig

test: pkg-config --modversion opencv4

# Directories
cameraImageOutputDirectory of configs/general.ini (/mnt/cameras) has two directories:
- `<cameraImageOutputDirectory>/camera_output` (output directory): the saved pictures and data files,
- `<cameraImageOutputDirectory>/camera_objects` (objects directory): the objects files (cubes and lights), objects0.dat
  has the cubes that tools/genobjects.py places.

The program and the tools create a directory (and its parents) when they save files there and it does not exist,
if it cannot be created, they print `Could not create directory <directory>`.

# Creating pictures (quick start)
1. Build the program:

       make

2. Select the cameras in configs/general.ini with cameraObjectsFile (the camera files are in configs/):
   - fisheye pictures: `cameraObjectsFile=cameraobjects_elp.ini` (6 ELP 180 degree fisheye cameras, fisheye lens
     model, the area outside of the lens circle is black),
   - non-fisheye pictures: `cameraObjectsFile=cameraobjects_ids.ini` (6 IDS cameras with a 4 mm lens, pinhole lens
     model) or `cameraObjectsFile=cameraobjects.ini` (6 cameras with a 35 mm lens, no distortion).

   The lens of every camera is cameraObjectDistortionModel<number> (fisheye or pinhole) of that file, so a file can
   also mix them. imageOutputScale of configs/general.ini sets the resolution of the saved pictures
   (0.1 is 1/10 of the camera resolution).
3. Create the objects files (cubes and lights) with tools/genobjects.py and select one with objectsFile of
   configs/general.ini. The objects files do not depend on the lens: genobjects.py places the cubes around the
   camera positions of configs/cameraobjects.ini, which are the same in all three camera files. Keep the fisheye
   and the non-fisheye pictures in their own cameraImageOutputDirectory, so they do not mix in one camera_output.
   Example when /mnt/cameras is empty:

   Non-fisheye, set in configs/general.ini:

       cameraImageOutputDirectory=/mnt/cameras
       cameraObjectsFile=cameraobjects_ids.ini
       objectsFile=objects1.dat

   and create the objects files:

       python3 tools/genobjects.py 1 10

   It prints `objects0.dat (it was missing)` and `objects1.dat` ... `objects10.dat`, and creates
   /mnt/cameras/camera_objects/objects0.dat (the cubes that the other files place randomly) and objects1.dat ...
   objects10.dat.

   Fisheye, set in configs/general.ini:

       cameraImageOutputDirectory=/mnt/cameras/fisheye
       cameraObjectsFile=cameraobjects_elp.ini
       objectsFile=objects1.dat

   and run the same command:

       python3 tools/genobjects.py 1 10

   It creates the same files to /mnt/cameras/fisheye/camera_objects: the same number always gives the same file,
   so objects1.dat is the same scene for both lenses and their pictures can be compared. The directories are
   created when they are missing.
4. Open the creator:

       ./prj-camera-image-creator

   It opens the objects file of objectsFile (objects1.dat above) from the camera_objects directory of
   cameraImageOutputDirectory, with the cameras of cameraObjectsFile, so with the fisheye settings of step 3 it opens
   /mnt/cameras/fisheye/camera_objects/objects1.dat with the fisheye cameras, and with the non-fisheye settings
   /mnt/cameras/camera_objects/objects1.dat with the IDS cameras.

   To open another created objects file, give it on the command line, for example objects5.dat of the same
   directory:

       ./prj-camera-image-creator --objectsFile=objects5.dat

   or change objectsFile in configs/general.ini. Close the creator and open it again for every objects file: one
   window shows one objects file. To change between fisheye and non-fisheye, change cameraImageOutputDirectory and
   cameraObjectsFile in configs/general.ini as in step 3 and open the creator again.

   The window shows the scene from the base camera. Keys 1-6 show the view of that camera,
   key 0 goes back to the base camera, the arrow keys turn the view, the mouse wheel moves it and key 'c' shows or hides
   the camera objects.
5. Press a key to save the pictures of all cameras:
   - 's' saves the picture (png) and the data file (.dat, the correct distance of every pixel) of every camera,
     these are the training images of prj-camera-image-learner,
   - 'a' saves only the pictures (png), without the data files.

   The files go to `<cameraImageOutputDirectory>/camera_output`, named
   `<objects file name>_<timestamp>_<camera number>.png` (and `.dat`), for example
   `objects1_20261108-092717_1.png` ... `objects1_20261108-092717_6.png`. The saved pictures never have the camera
   objects.

The 6 pictures of one save are one scene: prj-camera-image-viewer shows it with `--scene=objects1_20261108-092717`.
Many scenes at once: tools/genobjects.py and tools/takepictures.py (see Tools below), or
`prj-camera-image-creator --takePictures` (next section) for one scene without pressing keys.

# Example objects file
examples/objects_shapes.dat has all 4 object types (Cube, Ball, Cylinder and Cone), 10 objects around the cameras,
upright and turned (a cylinder and a cone lie on their side, a cone is upside down on its tip), with comments on
every line and on the values. Copy it to the objects directory and open it:

    cp examples/objects_shapes.dat /mnt/cameras/camera_objects/
    ./prj-camera-image-creator --objectsFile=objects_shapes.dat

examples/objects_cars.dat has the 3 car types, a sedan (Car), an SUV (Suv) and a sports car (SportCar), 7 cars
around the cameras:

    cp examples/objects_cars.dat /mnt/cameras/camera_objects/
    ./prj-camera-image-creator --objectsFile=objects_cars.dat

`Car=`, `Suv=` and `SportCar=` have the same values x/y/z/sizeX/sizeY/sizeZ/yaw/pitch/roll/texture as the other
objects. The car (src/scene/car_mesh.cpp) fits into the cube of the values: sizeX is its width with the side mirrors,
sizeY its height and sizeZ its length, its front is +z of the cube and its wheels touch the bottom of the cube
(y = sizeY/2 puts it on the floor). Realistic sizes:

| Type | Car | Values | Example |
|---|---|---|---|
| `Car` | sedan, 4 doors, hood, cabin and trunk, 4.6 m x 1.8 m x 1.45 m | 2000/1450/4600 | `Car=0/725/6500/2000/1450/4600/-90/0/0/car_red.png` |
| `Suv` | tall 2-box body, steep tailgate, high ground clearance, large wheels, roof rails, dark side skirts, 4.7 m x 1.9 m x 1.75 m | 2100/1750/4700 | `Suv=-4300/875/5000/2100/1750/4700/-90/0/0/car_silver.png` |
| `SportCar` | low 2-door coupe, long hood, fastback, large low-profile wheels, side intakes, rear wing, 4.4 m x 1.9 m x 1.25 m | 2050/1250/4400 | `SportCar=4300/625/5000/2050/1250/4400/-90/0/0/car_blue.png` |

The body has wheel arches, a hood, a cabin and a trunk or a tailgate. The texture is its paint (images/car_red.png,
car_blue.png, car_silver.png, car_white.png and car_black.png), the windows, tires, rims, lights, grille, license
plates and door handles have their own colors. A car is one surface number in the data files. The objects file lists
the cars after the cones: the cars, the SUVs and then the sports cars. tools/genobjects.py places 0-30 random cars.

## Cars of model files (Car_Audi_R8, Car_Toyota_Fortuner)
`Car_Audi_R8=x/z/yaw/texture` is an Audi R8 sports car and `Car_Toyota_Fortuner=x/z/yaw/texture` a Toyota Fortuner
SUV of 3D model files in modelsDirectory of configs/general.ini (the git repository prj-camera-image-models,
/home/timo/home/prj-camera-image-models), loaded with assimp (src/scene/model_mesh.cpp) and
scaled to their real length, Length=<mm> of the measure file:

| Key | Model file | Measure file | Class in the data files | Box (mm) |
|---|---|---|---|---|
| `Car_Audi_R8` | car/audi/sport/R8.creator_obj (simplified r8.obj, see below) | car/audi/sport/R8.dat | sports car (5) | 1968 x 1201 x 4429 |
| `Car_Toyota_Fortuner` | car/toyota/suv/Fortuner.creator_obj (simplified Fortuner.obj, see below) | car/toyota/suv/Fortuner.dat | SUV (4) | 2073 x 1701 x 4795 |
| `Car_Mercedes_SClass` | car/mercedes-benz/sedan/SClass.creator_obj (MB.W222.AMG.obj converted) | car/mercedes-benz/sedan/SClass.dat | sedan (3) | 2066 x 1451 x 5145 |

The car stands on the floor, x/z (mm) is its middle and yaw (degrees) turns its front from +z toward +x like the
other cars, for example (examples in /mnt/cameras/camera_objects/objects11.dat, objects12.dat and objects13.dat)

    Car_Audi_R8=0/6000/35/car_red.png
    Car_Toyota_Fortuner=0/6500/35/car_silver.png
    Car_Mercedes_SClass=0/6500/35/car_black.png

The texture is the paint of the body (the paint parts of the model: "body color" of the R8, the "carpaint" and
"Car_Paint" materials of the Fortuner), the other parts have the colors of their materials (the .mtl file, materials
with a texture image get the color of their name, for example "black" or "rim"). The windows are transparent glass
drawn after all opaque objects: the "glass window" and "glass lamp" parts of the R8 (35 % dark glass, the R8
materials have no transparency, the lamps and the red LED strips of the tail lights are seen through the lamp glass) and the transparent materials of the .mtl file (d < 1: the windows of the Fortuner, 50 % black glass,
and its lamp glasses), the interior of the car (seats, dashboard) is seen through them. The distances, the normals
and the surface numbers of the data files are on the glass (the data files are the same as with solid windows), a
click on a window shows the car ("Audi R8 sports car" or "Toyota Fortuner SUV" and the box), and the glass does not
cast shadows. The model files are right-handed, they are mirrored in x into the left-handed scene, so the car is not
a mirror image. Its cube is the box of the model (center at half its height), the objects file lists the model cars
after the children.

Every model is loaded once per process and all of its cars draw the same vertex buffer (the shader turns and moves
it, useRotation/transformRotation), so many cars of a model use the GPU memory of one. A model file that assimp reads
(obj...) is saved after its first load to ~/.cache/prj-camera-image-creator/<model name>-<hash>.mesh and the next
processes read it in a moment (the hash is of the paths, sizes and change times of the model, material and measure
files, so a changed file is loaded again and the old cache file is removed).

### Simplified models (.own_obj, .creator_obj)
The detailed models are simplified and saved in the own format of the creator, .own_obj or .creator_obj (the same
format, read in a moment, no cache file):

| File | Triangles | Size | From | Made with |
|---|---|---|---|---|
| R8.creator_obj | 40008 | 4.6 MB | r8.obj, 72202 triangles, 17 MB (removed) | `40000 --interiorWeight=0.25 --areaPower=0.5` |
| Fortuner.creator_obj | 59004 | 5 MB | Fortuner.obj, 6.26 million triangles, 547 MB (removed) | `48500 --interiorWeight=0.25` |
| SClass.creator_obj | 27808 | 1.2 MB | MB.W222.AMG.obj, 27832 triangles (13362 quads, removed) | converted as it is (--convertModel) |

Both keep the shape of the car. The Fortuner keeps most details, its logo and some thin trims are a little rougher
than in the original. The R8 with 40008 triangles has faint and broken Audi rings, a thinner chrome outline of the
grille and a few dark gaps at the edges of the doors (with 59984 triangles, `60000`, they were nearly like the
original). Fortuner.obj was much too detailed (most triangles in its wheels), so it was simplified by the surface area
(--areaPower 1, the default); with 40785 triangles (`29000 --interiorWeight=0.25`) its logo was distorted, the chrome
strips broken and some gaps opened at the edges of the panels. The R8 lost only 17 %, `--areaPower=0.5` keeps the
share of its small detailed parts (logos, chrome) and of its body (by area 1 the logos were faint, by triangles 0 the
body showed flat facets). The Mercedes S-Class (MB.W222.AMG.obj) has only 27832 triangles and smooth normals, it is converted as it is: subdivided once
(`--subdivide=1`, 111012 triangles) and decimated to 60000 its window frames were torn and black lines opened at the
panel gaps. Its lights, grille, badges and plates and its tires had texture images in MB.W222.AMG.mtl that were not
there (MB_W222_Photo_Textures.1001.png, Tire_Wheel_BaseColor.png), they get the colors of their names (grey, the
tires black), so the tail lights are light grey instead of red. To use another file, change the file of MODEL_FILES
in src/scene/model_mesh.cpp.

1. tools/simplify_model.py simplifies the model with Blender (headless): every object and material gets a share of
   the triangles by its surface area (at least 16, the dense small parts like wheel bolts lose the most, the large
   body panels keep their shape) and is decimated to it (Decimate modifier, collapse), the normals are smooth inside
   the surfaces and sharp at the edges of over 30 degrees. The output obj has the same object and material names and
   the mtllib of the input, so the material file of the input (linked or copied next to it) gives its colors:

       ln -s /home/timo/home/prj-camera-image-models/car/toyota/suv/Fortuner.mtl /tmp/simplify/Fortuner.mtl
       blender -b --factory-startup -P tools/simplify_model.py -- /home/timo/home/prj-camera-image-models/car/toyota/suv/Fortuner.obj /tmp/simplify/Fortuner_low.obj 48500 --interiorWeight=0.25

2. The creator converts it (assimp and the material file) into .own_obj:

       ./prj-camera-image-creator --convertModel=/tmp/simplify/Fortuner_low.obj --output=/home/timo/home/prj-camera-image-models/car/toyota/suv/Fortuner.creator_obj

.own_obj (little-endian binary, src/scene/model_mesh.cpp): char[4] "OOBJ", uint32 version (1), uint32 count of the
parts, then every part (a mesh of one material): uint32 length and the characters of its name and of its material
name, float diffuse r/g/b (Kd), uint8 has diffuse, float opacity (d), uint8 has texture (map_Kd), uint32 vertex
count, uint32 triangle count, float x/y/z of the vertices, float normal x/y/z, float s/t, uint32 3 vertices of every
triangle. The coordinates are those of the model file (its units and axes, y up, front +z); the paint, glass and
colors come from the part and material names and values like from an obj file.

examples/objects_people.dat has standing men (Man), women (Woman) and children (Child) around the cameras and a car
next to them:

    cp examples/objects_people.dat /mnt/cameras/camera_objects/
    ./prj-camera-image-creator --objectsFile=objects_people.dat

`Man=`, `Woman=` and `Child=` have the same values x/y/z/sizeX/sizeY/sizeZ/yaw/pitch/roll/texture as the other
objects. The standing person (src/scene/human_mesh.cpp, the arms down at the sides) fills the cube of the values:
sizeX is the width from hand to hand, sizeY the height and sizeZ the depth (from the back to the toes), the person
looks toward +z of the cube and stands on its bottom (y = sizeY/2 puts the person on the floor). Scale all 3 sizes the
same for another height (a man of 1.70 m is 529/1700/293): size = normal size * height / normal height.
examples/objects_people_sizes.dat has men, women and children of 5 heights each (10 cm smaller, 5 cm smaller, the
normal height, 5 cm bigger and 10 cm bigger) in 3 rows in front of camera 1:

    cp examples/objects_people_sizes.dat /mnt/cameras/camera_objects/
    ./prj-camera-image-creator --objectsFile=objects_people_sizes.dat

| Type | Person | Values | Example |
|---|---|---|---|
| `Man` | 1.80 m, T-shirt, jeans with a belt, short hair | 560/1800/310 | `Man=0/900/3000/560/1800/310/180/0/0/shirt_blue.png` |
| `Woman` | 1.65 m, T-shirt, knee-length skirt, long hair to the shoulders | 490/1650/300 | `Woman=3250/825/-6000/490/1650/300/0/0/0/shirt_red.png` |
| `Child` | 1.20 m (about 7 years), T-shirt, shorts, sneakers, short hair | 360/1200/215 | `Child=2650/600/-5900/360/1200/215/0/0/0/shirt_green.png` |

The example of the man stands 3 m in front of camera 1 and looks at it. The texture is the shirt (images/shirt_blue.png,
shirt_red.png, shirt_white.png, shirt_green.png and shirt_gray.png), the people have hair, eyes, eyebrows, a nose, a
mouth, ears, hands and shoes. A person is one surface number in the data files, the objects file lists the men, the
women and then the children after the sports cars. tools/genobjects.py places 0-60 random people.

# Taking pictures
    prj-camera-image-creator --takePictures

Starts the program, saves the pictures and data files of all cameras exactly like pressing 's'
(into the output directory, from the objects file of objectsFile) and then exits with code 0.
If an unknown argument is given, the program prints the usage and exits with code 1.

    prj-camera-image-creator --takePictures --silent

Does the same without showing the window and without X, --silent can be used only together with --takePictures.
The OpenGL context is made with EGL straight on the GPU (a 1920x1080 pbuffer instead of the window), so it works also on
a computer without X, for example Ubuntu Server with the NVIDIA driver (its libEGL and the EGL_EXT_device_enumeration
and EGL_EXT_platform_device extensions, libegl-dev for building). The program prints the GPU it renders on.
Without --silent the window uses X as before.

    prj-camera-image-creator --takePictures --silent --gpu=4060

`--gpu=<part of the GPU name>` selects the GPU of --silent by its name (GL_RENDERER, case does not matter), for example
the RTX 4060 when the other cards train the learner; without it the first GPU is used (not a software renderer).
--gpu can be used only together with --takePictures --silent.

# Hidden objects of the data files
The data files have also the hidden objects of every pixel (section "HIDN" at the end, see `saveData()` of
`src/scene/camera_image_saver.cpp`): up to 4 objects behind the visible surface of the pixel, nearest first, their
surface numbers and the distances where the ray of the pixel enters them. The floor, the sky and the object of the
visible surface are not hidden objects. They are found by depth peeling: after the distance and the surface pass the
scene is drawn again once per layer, and the shader discards the floor and the surfaces that the pixel already has (the
peel texture), so the nearest fragment is the next object. A car fully behind a cube has its class and box in the
object list and its pixels in the hidden objects of the pixels of the cube. The learner (`--hiddenObjects`) learns them;
the older learner and viewer read the files as before, they stop after the object list.

The data files end with the lights (section "LGHT", see `saveData()` of `src/scene/camera_image_saver.cpp`): the
ambient light, every spot light (position, direction, inner and outer angle, color) and, of every spot light at every
pixel, the light without the shadows and the light that the pixel gets (0-255). A shadow is where a spot light reaches
the surface but something blocks it (a darker area of the same plane), a lit area is where the pixel gets its light (a
brighter area of the same plane). They are rendered like the distance pass with the light pass of the shader, so they
are of the same surface as the distance of the pixel.

# Writing the shapes of the cars and the people for the learner
    prj-camera-image-creator --writeModelShapes=model_shapes.bin

Writes the shapes of the generated cars (sedan, SUV, sports car) and people (man, woman, child) normalized to their
boxes (every vertex divided by the size of the box, front toward +z, y up) and exits without a window. The model loss of
prj-camera-image-learner (`--modelLoss=<file>`) compares the cars and the people of the images with these shapes. The
format is in `writeModelShapes()` of `src/main.cpp`.

# Saving only the pictures
Key 's' saves the picture (png) and the data file (.dat) of every camera into the output directory, key 'a' saves
only the pictures in the same way (same file names, resolution and lens), without the data files.
The saved pictures and data files never have the camera objects, even if they are shown in the window (key 'c'),
like the training images of prj-camera-image-learner.

# Selecting the objects file
    prj-camera-image-creator --objectsFile=objects1.dat

Uses the given file of the objects directory (`<cameraImageOutputDirectory>/camera_objects`) instead of
objectsFile of configs/general.ini,
it can be used together with --takePictures, for example:

    prj-camera-image-creator --objectsFile=objects5.dat --takePictures

# Showing or hiding the cameras
    prj-camera-image-creator --camerasVisible=0

--camerasVisible=0 hides and --camerasVisible=1 shows the cameras at the start, instead of camerasVisible
of configs/general.ini, key 'c' still toggles them. The label next to the "Hidden areas" label shows "Cameras: shown"
or "Cameras: hidden".

# Showing what the cameras cannot see
Key 'h' changes between 3 modes of the surfaces and the sky that none of the cameras can see (the hidden areas),
the label next to the "Click a pixel" label shows the mode:

* "Hidden areas: shown": everything is shown normally (at the start)
* "Hidden areas: black": every hidden surface (floor, cubes, balls, cylinders, cones, cars, people, camera objects)
  and the hidden sky are black
* "Hidden areas: known objects": the hidden areas of the cars and the people are shown normally, the other
  hidden areas (ground, sky, cubes, balls, cylinders, cones and camera objects) are black

Pressing 'h' again after the third mode shows everything normally. A camera sees a pixel if its lens puts it inside the saved image
(resolution of imageOutputScale, distortion and field of view of cameraObjectsFile) and no nearer surface is
in front of it (the camera objects never block the view, because they are not in the saved pictures).
Saved pictures are not changed by 'h'.

# Distance and object of a pixel
Left mouse click on a pixel shows its distance and what object it is in the label at the top left corner (white text
on a blue background, "Click a pixel" before the first click):

    <x>/<y> Distance: <distance> mm, <object>

x/y is the window pixel from the top left corner and the distance is from the position of the current view (base camera
or camera object) to the surface at that pixel, rendered like the distances of the saved data files. In the camera
object view the text starts with "Camera <number>". The object is the class of the surface, as in the OBJS section of
the data files:

* "Ground": the floor and the direction lines
* "Unknown object": a cube, ball, cylinder or cone
* "Man", "Woman" or "Child" and the height of the person, e.g. "Woman, height 1650 mm"
* "Sedan", "SUV" or "Sports car" and its length x width x height, e.g. "SUV, 4700 x 1900 x 1750 mm"
* "Camera object": a camera object of the scene

Examples:

    1176/391 Distance: 7154 mm, Woman, height 1650 mm
    Camera 2 412/530 Distance: 9675 mm, SUV, 4700 x 1900 x 1750 mm
    586/751 Distance: 3008 mm, Ground

"<x>/<y> Sky" means no surface at that pixel, "Distance: N/A" is outside of the image of the camera object view.

## Sub-surface of a pixel
Below the label the click shows the sub-surface of the pixel (the same as `prj-camera-image-learner --subSurfaces`,
src/network/sub_surface.h) and its geometry in meters (world x right, y up, z forward, the floor is y = 0):

| Sub-surface | Of | Geometry |
|---|---|---|
| side wall +x, -x, +y, -y, +z or -z | a flat face of a cube (its own axes) | center, normal and the corners of the face above the floor, a corner "(cut)" is where the floor cuts the face (a face partly under the floor has 3-5 corners) |
| curved wall | the side of a cylinder | radii, height, the visible angles around the axis (0 is +z of the object, positive turns to +x), center, axis, radius directions, where the visible part begins and ends (bottom - top) |
| cone wall | the side of a cone | the same as a curved wall, the center is the center of the base |
| round wall | an end of a cylinder or the base of a cone | radii, center, normal, radius directions, the visible angles, where the floor cuts it |
| ball | a ball (ellipsoid) | the 3 radii, center, their directions, the visible angles and heights |
| free-form | a car or a person | its box: center and size |
| floor | the ground | |

For example:

    Sub-surface: curved wall of the cylinder (surface 82): radii 0.42/0.17 m, height 0.43 m, visible 104-275 degrees, cut by the floor
    center -3.57/0.26/-1.77 m, axis -0.43/0.14/-0.89, radius directions -0.67/0.61/0.42 and -0.60/-0.78/0.17, visible heights -0.21-0.21 m of the axis
    begins at -3.73/0.51/-1.42 - -3.91/0.56/-1.79, ends at -3.33/0.00/-2.01 (cut) - -3.39/0.02/-2.13 m

The visible part is the part that the current view sees (every pixel of the view is put to its distance along its ray,
the point in the coordinates of its object tells the sub-surface), the corners of a side wall are the corners of the
whole face above the floor. All values are also printed to the log. src/network/sub_surface.* and
src/network/pixel_label.h are copies of the sources of prj-camera-image-learner: `make update-learner` (LEARNER_PATH, default ../prj-camera-image-learner) copies
them again, then `make clean` and `make`.

# Tools

## tools/takepictures.py
Takes the pictures of every .dat file of the objects directory (like `--takePictures --silent --camerasVisible=0 --objectsFile=<file>`)
into the output directory, the windows are not shown. Build the program first with make.

    python3 tools/takepictures.py [--t<number of threads>] [--gpu=<part of the GPU name>]

--t<number> runs that many programs at the same time, for example `--t8`, default is 1.
--gpu=<part of the GPU name> is given to the programs (see --silent), for example `--gpu=4060`. The programs do not need X.
Each program uses about 0.5 GB memory, on a 16 core machine 8 threads was about 7 times faster than 1 thread,
more than 8 threads was not faster.

Previous files of the output directory are first moved to /tmp/image-creator-<timestamp>.
If all pictures are created, the previous files are removed.
If even one objects file fails, the script stops, prints which file failed, removes the new files
and moves the previous files back to the output directory.

## tools/genobjects.py
Generates random objects files into the objects directory. Needs only Python 3.

    python3 tools/genobjects.py <first> <last> [--objectsDirectory=<directory>]

For example `python3 tools/genobjects.py 1 99` writes objects1.dat ... objects99.dat of the objects directory
(existing files with the same names are overwritten), `--objectsDirectory=<directory>` writes them into another
directory instead (objects0.dat is read from there, or created there when it is missing).

Every file has:
- the cubes (sizes and textures) of objects0.dat 3 times (108 objects, BASE_COPIES of the script), every one randomly a
  cube (`Cube=`), a ball (`Ball=`), a cylinder (`Cylinder=`) or a cone (`Cone=`), each with the chance 1/4 (SHAPES of
  the script), placed randomly around 0/0/0 at 1.5-30 m distance with random yaw, pitch and roll, every object touches the floor and can be partly under
  it, they do not overlap,
- all four have the same values x/y/z/sizeX/sizeY/sizeZ/yaw/pitch/roll/texture: x/y/z is the center,
  sizeX/sizeY/sizeZ the width, height and depth, yaw/pitch/roll turn it like a cube and the texture is one of the
  wood and brick images of objects0.dat (images folder). A ball is the ellipsoid that fits into the cube of the same
  values (the sizes are its diameters), a cylinder fits into it with its axis along the y axis of the cube (sizeY is
  its height, sizeX and sizeZ the diameters of its elliptic ends) and a cone fits into it with its base (the
  ellipse of the diameters sizeX and sizeZ) at the bottom of the cube (-y) and its tip at the middle of the top
  (+y), for example
  `Ball=7290.0/270.7/1310.0/1440.0/720.0/580.0/78.0/152.0/10.5/wood3.png`,
  `Cylinder=-2610.0/271.5/-410.0/520.0/790.0/560.0/174.4/354.8/84.5/wood5.png` and
  `Cone=-1350.0/418.0/1530.0/440.0/710.0/740.0/241.3/33.0/41.4/wood2.png`,
- 0-30 cars, each randomly a sedan (`Car=`), an SUV (`Suv=`) or a sports car (`SportCar=`) with the chance 1/3,
  5 % smaller ... 5 % bigger than its normal size, a random paint (car_*.png), and 0-60 people, each randomly a man
  (`Man=`), a woman (`Woman=`) or a child (`Child=`) with the chance 1/3, 10 cm smaller ... 10 cm bigger than the
  normal height (all sizes scaled the same), a random shirt (shirt_*.png). They stand still on the floor (pitch and
  roll 0) with a random heading (yaw), randomly around 0/0/0 at 1.5-30 m distance, for example
  `Car=2140.0/707.2/-12130.0/1951.0/1414.5/4487.3/273.9/0.0/0.0/car_white.png` and
  `Woman=1540.0/778.0/26570.0/462.1/1556.1/282.9/233.8/0.0/0.0/shirt_blue.png`,
- nothing touches a car or a person: the cubes, balls, cylinders and cones are at least 10 cm from the cars and at
  least 1 cm from the people, the people and the cars are at least 1 cm from each other (the distances are between
  the boxes of the objects, so the real objects are at least this far),
- every object is at least 1000 mm from the cameraObjectPosition<number> positions of configs/cameraobjects.ini,
- every cube, ball, cylinder and cone is visible from the position 0/1000/0 mm (at least 30% of its surface seen from
  there past the other cubes, balls, cylinders and cones),
- 1-3 white spot lights with random positions and directions, each lights at least 5 cubes, balls, cylinders or
  cones (the cars and the people cast shadows too),
- ambient light 0.1-0.5.

The result depends only on the file number, so the same number always gives the same file. Every object is one
surface number in the data files: a cube has 6 flat faces, the normals of a ball change smoothly over it, a cylinder
has a smooth side and 2 flat ends, a cone a smooth side and a flat base, a car or a person is one surface too.
Use a file with `objectsFile=objects1.dat` in configs/general.ini.

If objects0.dat is missing from the objects directory, it is created first (and printed as
`objects0.dat (it was missing)`), it has:
- 9 random cubes in each of the 4 corners (-x/-z, +x/-z, -x/+z, +x/+z), 36 cubes, at 1.5-15 m distance from 0/0/0,
  every side 300-1500 mm, random texture (wood1-6.png, brick1-2.png), random yaw, pitch and roll,
  every cube touches the floor and can be partly under it, cubes do not overlap and they are at least 1000 mm from
  the cameraObjectPosition<number> positions,
- 1-5 white spot lights with random positions and directions, each lights at least 5 cubes,
- ambient light 0.1-0.5.

The created objects0.dat is always the same. An existing objects0.dat is never changed.
