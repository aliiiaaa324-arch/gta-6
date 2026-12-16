# cmake -DBUNDLE=<app bundle> -DICON_DIR=<dir with AppIcon*.png> -P copy_app_icons.cmake
#
# Copies the loose app-icon PNGs (named by CFBundleIcons in App/Info.plist) into the bundle. Under the Xcode generator the bundle
# path the generator expression yields still contains the build-setting reference ${EFFECTIVE_PLATFORM_NAME}, which a VERBATIM
# custom command escapes, so it reaches this script literally (the first CI run with the icons failed on exactly that). Xcode puts
# the real location in the environment of every script phase, so that wins; the other generators pass a real path in BUNDLE.
if(DEFINED ENV{TARGET_BUILD_DIR} AND DEFINED ENV{FULL_PRODUCT_NAME})
  set(dest "$ENV{TARGET_BUILD_DIR}/$ENV{FULL_PRODUCT_NAME}")
else()
  set(dest "${BUNDLE}")
endif()
if(NOT IS_DIRECTORY "${dest}")
  message(FATAL_ERROR "copy_app_icons: the bundle directory does not exist: ${dest}")
endif()
file(GLOB icons "${ICON_DIR}/AppIcon*.png")
if(NOT icons)
  message(FATAL_ERROR "copy_app_icons: no AppIcon*.png in ${ICON_DIR}")
endif()
file(COPY ${icons} DESTINATION "${dest}")
