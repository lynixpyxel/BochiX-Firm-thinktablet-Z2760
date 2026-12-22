################################################################################
#
# lvgl
#
################################################################################

LVGL_VERSION = 9.2.2
LVGL_SITE = $(call github,lvgl,lvgl,v$(LVGL_VERSION))
LVGL_LICENSE = MIT
LVGL_LICENSE_FILES = LICENCE.txt
LVGL_INSTALL_STAGING = YES
LVGL_INSTALL_TARGET = NO

define LVGL_COPY_CONF
	cp -f $(LVGL_PKGDIR)/lv_conf.h $(@D)/lv_conf.h
endef
LVGL_PRE_CONFIGURE_HOOKS += LVGL_COPY_CONF

LVGL_CONF_OPTS = \
	-DBUILD_SHARED_LIBS=OFF \
	-DLV_CONF_INCLUDE_SIMPLE=ON \
	-DLV_LVGL_H_INCLUDE_SIMPLE=ON \
	-DLV_CONF_BUILD_DISABLE_THORVG_INTERNAL=ON \
	-DLV_CONF_BUILD_DISABLE_EXAMPLES=ON \
	-DLV_CONF_BUILD_DISABLE_DEMOS=ON

$(eval $(cmake-package))
