# cmake -DBUNDLE=<app bundle> -DICON_DIR=<dir with AppIcon*.png and Fonts/> -DFRAME_TEST=<dir> -P copy_resources.cmake
#
# Copies the loose app-icon PNGs (named by CFBundleIcons in App/Info.plist), the logo (VIaLogo in App/UI/Components.mm), the fonts
# (App/UI/Theme.mm) and the frame test's program into the bundle. Under the Xcode generator the bundle
# path the generator expression yields still contains the build-setting reference ${EFFECTIVE_PLATFORM_NAME}, which a VERBATIM
# custom command escapes, so it reaches this script literally (the first CI run with the icons failed on exactly that). Xcode puts
# the real location in the environment of every script phase, so that wins; the other generators pass a real path in BUNDLE.
if(DEFINED ENV{TARGET_BUILD_DIR} AND DEFINED ENV{FULL_PRODUCT_NAME})
  set(dest "$ENV{TARGET_BUILD_DIR}/$ENV{FULL_PRODUCT_NAME}")
else()
  set(dest "${BUNDLE}")
endif()
if(NOT IS_DIRECTORY "${dest}")
  message(FATAL_ERROR "copy_resources: the bundle directory does not exist: ${dest}")
endif()
file(GLOB icons "${ICON_DIR}/AppIcon*.png")
if(NOT icons)
  message(FATAL_ERROR "copy_resources: no AppIcon*.png in ${ICON_DIR}")
endif()
file(GLOB fonts "${ICON_DIR}/Fonts/*.ttf")
if(NOT fonts)
  message(FATAL_ERROR "copy_resources: no fonts in ${ICON_DIR}/Fonts")
endif()
file(GLOB font_licences "${ICON_DIR}/Fonts/*-OFL.txt")
file(COPY ${icons} "${ICON_DIR}/Logo@3x.png" "${ICON_DIR}/Name@3x.png" ${fonts} DESTINATION "${dest}")
file(COPY ${font_licences} DESTINATION "${dest}/Licenses")
file(COPY "${FRAME_TEST}/" DESTINATION "${dest}/FrameTest")
