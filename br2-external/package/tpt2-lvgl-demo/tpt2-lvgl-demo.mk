################################################################################
#
# tpt2-lvgl-demo
#
################################################################################

TPT2_LVGL_DEMO_VERSION = 1.0.0
TPT2_LVGL_DEMO_SITE = $(TPT2_LVGL_DEMO_PKGDIR)/src
TPT2_LVGL_DEMO_SITE_METHOD = local
TPT2_LVGL_DEMO_DEPENDENCIES = lvgl

$(eval $(cmake-package))
