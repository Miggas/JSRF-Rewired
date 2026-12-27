/* vk_window.c: the Vulkan backend's frames in the game window (vk.h): a swapchain on it, made again
 * when the window's size or the v-sync setting changes. A frame is copied in, fitted, by the batch
 * that drew it. */
#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#endif
#include "vk.h"
#include "vk_record.h"
#include "spent.h"
#include <SDL.h>
#include "present_options.h"
#include <stdio.h>
#include <string.h>
#if !defined(_WIN32)
#include <SDL_vulkan.h>
#endif

void xbox_PresentFit(int cw, int ch, int *dw, int *dh);      /* window.c */
int  xbox_PresentEdgeBars(void);                             /* ...the bars in the picture's own colour */
void window_GLOwned(void);                                   /* ...it paints no frames itself any more */
#if defined(_WIN32)
void *window_Hwnd(void);
#else
void window_Attach(void *sdl_window);
void window_Pump(void);
static SDL_Window *s_sdl;
#endif

#define MAX_IMAGES 8
#define ACQUIRES 4
static VkSurfaceKHR s_surf;
static VkSwapchainKHR s_sc;
static VkImage s_img[MAX_IMAGES];
static VkImageView s_view[MAX_IMAGES];     /* our menus are drawn into it */
static VkFormat s_fmt;
static VkSemaphore s_shown[MAX_IMAGES];    /* an image's copy done: its present waits for it */
static VkSemaphore s_got[ACQUIRES];        /* an image handed over: the copy waits for it */
static uint64_t s_got_mark[ACQUIRES];
static uint32_t s_nimg;
static VkExtent2D s_ext;
static int s_state;                        /* 0 nothing shown yet, 1 working, -1 it can't be */
static int s_stale, s_vsync;

void *vkw_instance_window(void)
{
#if defined(_WIN32)
    return NULL;
#else
    if (!s_sdl) {
        if (SDL_InitSubSystem(SDL_INIT_VIDEO))
            return NULL;
        s_sdl = SDL_CreateWindow("JSRF", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480,
                                 SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    }
    return s_sdl;
#endif
}

/* the window's client area; 0: no window yet */
static int client_size(int *w, int *h)
{
#if defined(_WIN32)
    RECT r;
    HWND hw = (HWND)window_Hwnd();
    if (!hw || !GetClientRect(hw, &r))
        return 0;
    *w = r.right - r.left; *h = r.bottom - r.top;
#else
    if (!s_sdl)
        return 0;
    SDL_Vulkan_GetDrawableSize(s_sdl, w, h);
#endif
    return 1;
}

static int make_surface(void)
{
    VkBool32 can = VK_FALSE;
    int i;
#if defined(_WIN32)
    VkWin32SurfaceCreateInfoKHR ci = { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    ci.hinstance = GetModuleHandleA(NULL);
    ci.hwnd = (HWND)window_Hwnd();
    if (!vkd_ok(vkCreateWin32SurfaceKHR(g_vk.inst, &ci, NULL, &s_surf), "vkCreateWin32SurfaceKHR"))
        return 0;
#else
    window_Attach(s_sdl);
    if (!SDL_Vulkan_CreateSurface(s_sdl, g_vk.inst, &s_surf)) {
        VK_LOG("no surface on the window: %s\n", SDL_GetError());
        return 0;
    }
#endif
    vkGetPhysicalDeviceSurfaceSupportKHR(g_vk.pd, g_vk.qfam, s_surf, &can);
    if (!can) {
        VK_LOG("this device can't show frames in the window\n");
        return 0;
    }
    for (i = 0; i < ACQUIRES; i++) {
        VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        if (!vkd_ok(vkCreateSemaphore(g_vk.dev, &si, NULL, &s_got[i]), "vkCreateSemaphore"))
            return 0;
    }
    return 1;
}

static const char *mode_name(VkPresentModeKHR m)
{
    return m == VK_PRESENT_MODE_FIFO_KHR ? "waiting for the screen" : m == VK_PRESENT_MODE_MAILBOX_KHR
           ? "the newest frame, no tearing" : "at once";
}

/* the swapchain for a w x h window. 1 made, 0 can't be, -1 not now (no size) */
static int make_swapchain(int w, int h)
{
    VkSurfaceCapabilitiesKHR caps;
    VkSurfaceFormatKHR fm[64], *f = NULL;
    VkPresentModeKHR pm[16], mode = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t nf = 64, npm = 16, i, k;
    static const VkFormat pref[2] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM };
    VkSwapchainCreateInfoKHR ci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    VkSwapchainKHR old = s_sc;
    VkFormatProperties fp;
    static int said;

    if (!vkd_ok(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_vk.pd, s_surf, &caps), "the window's surface"))
        return 0;
    if (caps.currentExtent.width != 0xFFFFFFFFu) {
        w = (int)caps.currentExtent.width;
        h = (int)caps.currentExtent.height;
    }
    if (w <= 0 || h <= 0)
        return -1;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(g_vk.pd, s_surf, &nf, fm) < 0)
        nf = 0;
    /* plain 8 bits: the game's colours are as a screen wants them already */
    for (k = 0; k < 2 && !f; k++)
        for (i = 0; i < nf && !f; i++)
            if (fm[i].format == pref[k]) f = &fm[i];
    if (!f) {
        VK_LOG("the window offers no plain 8-bit format (%u others)\n", nf);
        return 0;
    }
    vkGetPhysicalDeviceFormatProperties(g_vk.pd, f->format, &fp);
    if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)
            || !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        VK_LOG("the window's images can't be copied into\n");
        return 0;
    }
    s_vsync = present_vsync();
    if (!s_vsync && vkGetPhysicalDeviceSurfacePresentModesKHR(g_vk.pd, s_surf, &npm, pm) >= 0) {
        for (i = 0; i < npm; i++)
            if (pm[i] == VK_PRESENT_MODE_IMMEDIATE_KHR && mode == VK_PRESENT_MODE_FIFO_KHR) mode = pm[i];
            else if (pm[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = pm[i];
    }
    ci.surface = s_surf;
    ci.minImageCount = caps.minImageCount + 1;
    if (mode == VK_PRESENT_MODE_MAILBOX_KHR && ci.minImageCount < 3) ci.minImageCount = 3;
    if (caps.maxImageCount && ci.minImageCount > caps.maxImageCount) ci.minImageCount = caps.maxImageCount;
    ci.imageFormat = f->format;
    ci.imageColorSpace = f->colorSpace;
    ci.imageExtent.width = (uint32_t)w;
    ci.imageExtent.height = (uint32_t)h;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                        ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;

    vkd_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    vkr_drain();                               /* (the queue is its thread's) */
    vkDeviceWaitIdle(g_vk.dev);                /* the old one's images and semaphores are free then */
    for (i = 0; i < s_nimg; i++) {
        vkDestroySemaphore(g_vk.dev, s_shown[i], NULL);
        if (s_view[i]) vkDestroyImageView(g_vk.dev, s_view[i], NULL);
        s_shown[i] = VK_NULL_HANDLE;
        s_view[i] = VK_NULL_HANDLE;
    }
    s_nimg = 0;
    s_sc = VK_NULL_HANDLE;
    i = (uint32_t)vkd_ok(vkCreateSwapchainKHR(g_vk.dev, &ci, NULL, &s_sc), "vkCreateSwapchainKHR");
    if (old)
        vkDestroySwapchainKHR(g_vk.dev, old, NULL);
    if (!i)
        return 0;
    s_nimg = MAX_IMAGES;
    if (vkGetSwapchainImagesKHR(g_vk.dev, s_sc, &s_nimg, s_img) != VK_SUCCESS) {
        VK_LOG("a swapchain of more than %d images\n", MAX_IMAGES);
        s_nimg = 0;
        return 0;
    }
    for (i = 0; i < s_nimg; i++) {
        VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = s_img[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = f->format;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
        if (!vkd_ok(vkCreateSemaphore(g_vk.dev, &si, NULL, &s_shown[i]), "vkCreateSemaphore")
                || !vkd_ok(vkCreateImageView(g_vk.dev, &vi, NULL, &s_view[i]), "vkCreateImageView"))
            return 0;
    }
    s_fmt = f->format;
    s_ext = ci.imageExtent;
    s_stale = 0;
    if (said++ < 12)
        VK_LOG("window %ux%u: %u images, shown %s (v-sync %s)\n", s_ext.width, s_ext.height, s_nimg,
               mode_name(mode), s_vsync ? "on" : "off");
    return 1;
}

static void barrier(VkImage img, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                    VkPipelineStageFlags2 ds, VkAccessFlags2 da)
{
    VkImageMemoryBarrier2 b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    b.srcStageMask = ss; b.srcAccessMask = sa;
    b.dstStageMask = ds; b.dstAccessMask = da;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = b.subresourceRange.layerCount = 1;
    vkrCmdImageBarrier(&b);
}

/* the picture's columns x0..x1 stretched over the window's rectangle, turned over (its rows are
 * bottom-up, the window's top-down) */
static void stretch(VkImg *img, uint32_t k, int x0, int y0, int x1, int y1, int dx0, int dy0, int dx1, int dy1, VkFilter f)
{
    VkImageBlit b;
    if (dx1 <= dx0 || dy1 <= dy0)
        return;
    memset(&b, 0, sizeof b);
    b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
    b.srcOffsets[0].x = x0; b.srcOffsets[0].y = y0;
    b.srcOffsets[1].x = x1; b.srcOffsets[1].y = y1; b.srcOffsets[1].z = 1;
    b.dstOffsets[0].x = dx0; b.dstOffsets[0].y = dy1;
    b.dstOffsets[1].x = dx1; b.dstOffsets[1].y = dy0; b.dstOffsets[1].z = 1;
    vkrCmdBlitImage(img->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_img[k],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &b, f);
}

/* the next copy over the last ones */
static void after_copies(uint32_t k)
{
    const VkPipelineStageFlags2 t = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    const VkImageLayout l = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier(s_img[k], l, l, t, VK_ACCESS_2_TRANSFER_WRITE_BIT, t, VK_ACCESS_2_TRANSFER_WRITE_BIT);
}

/* the frame into swapchain image k, fitted. Around it, black or (edge bars) the colour of the
 * picture's own left edge. rowk > 0: a wide menu, its picture whole within that part of the width;
 * the columns at the edges of that part fill the sides. Then our menus. */
static void copy_in(VkImg *img, uint32_t k, double rowk)
{
    const VkClearColorValue black = { { 0.0f, 0.0f, 0.0f, 1.0f } };
    const VkPipelineStageFlags2 copy = VK_PIPELINE_STAGE_2_TRANSFER_BIT, draw = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    const int cw = (int)s_ext.width, ch = (int)s_ext.height, sw = (int)img->w, sh = (int)img->h;
    int dw, dh, dx, dy;
    xbox_PresentFit(cw, ch, &dw, &dh);
    if (dw > cw) dw = cw;
    if (dh > ch) dh = ch;
    dx = (cw - dw) / 2; dy = (ch - dh) / 2;
    vkd_use(img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy, VK_ACCESS_2_TRANSFER_READ_BIT);
    /* (from the stage the image is waited for at) */
    barrier(s_img[k], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, copy, 0, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    if (dw != cw || dh != ch) {
        if (xbox_PresentEdgeBars() && sw > 4 && sh > 4)
            stretch(img, k, 2, sh / 2, 3, sh / 2 + 1, 0, 0, cw, ch, VK_FILTER_NEAREST);
        else
            vkrCmdClearColorImage(s_img[k], &black);
        after_copies(k);
    }
    stretch(img, k, 0, 0, sw, sh, dx, dy, dx + dw, dy + dh, VK_FILTER_LINEAR);
    if (rowk > 0.0 && sw >= 16 && sh >= 16 && dw >= 16) {
        const int el = (int)(sw * (1.0 - rowk) * 0.5 + 0.5);       /* where the menu's own picture begins */
        const int in = sw / 320 > 1 ? sw / 320 : 1;                /* a pixel or two inside it */
        const int ex = (int)((double)dw * (el + in) / sw + 0.5);   /* shown width to fill, each side */
        if (el > in && el + in < sw / 2) {
            after_copies(k);
            stretch(img, k, el + in, 0, el + in + 1, sh, dx, dy, dx + ex, dy + dh, VK_FILTER_NEAREST);
            stretch(img, k, sw - el - in - 1, 0, sw - el - in, sh, dx + dw - ex, dy, dx + dw, dy + dh, VK_FILTER_NEAREST);
        }
    }
    barrier(s_img[k], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            draw, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    vk_post_menus(s_view[k], s_fmt, cw, ch);
    /* (to the stage s_shown's signal follows) */
    barrier(s_img[k], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, draw, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, copy, 0);
}

int vkw_present(VkImg *img, double rowk)
{
    static unsigned turn;
    VkResult r = VK_ERROR_OUT_OF_DATE_KHR;
    uint32_t k = 0;
    uint64_t t;
    int w = 0, h = 0, g = (int)(turn % ACQUIRES), tries;

    if (s_state < 0 || g_vk.lost || !client_size(&w, &h))
        return 0;
    if (w <= 0 || h <= 0)
        return 1;                              /* minimised: nothing to show */
    if (!s_surf && !make_surface()) {
        s_state = -1;
        return 0;
    }
#if !defined(_WIN32)
    window_Pump();                             /* its events, once a frame (on Windows it has a thread) */
#endif
    if (s_state > 0) {                         /* how the last one went: the swapchain is ours again */
        const VkResult last = vkr_presented();
        if (last == VK_ERROR_OUT_OF_DATE_KHR || last == VK_SUBOPTIMAL_KHR)
            s_stale = 1;
        else if (!vkd_ok(last, "vkQueuePresentKHR"))
            return 0;
    }
    if (s_vsync != present_vsync())
        s_stale = 1;
    vkd_wait(s_got_mark[g], ~0ull);            /* this semaphore's last use */
    for (tries = 0; tries < 2 && r == VK_ERROR_OUT_OF_DATE_KHR; tries++) {
        if (!s_sc || s_stale || (int)s_ext.width != w || (int)s_ext.height != h) {
            int m = make_swapchain(w, h);
            if (!m) {
                s_state = -1;
                VK_LOG("frames go to the window through the CPU\n");
                return 0;
            }
            if (m < 0)
                return 1;
        }
        t = SDL_GetPerformanceCounter();
        r = vkAcquireNextImageKHR(g_vk.dev, s_sc, 1000000000ull, s_got[g], VK_NULL_HANDLE, &k);
        g_render_spent.picture += (double)(SDL_GetPerformanceCounter() - t) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        if (r == VK_ERROR_OUT_OF_DATE_KHR)
            s_stale = 1;
    }
    if (r == VK_TIMEOUT || r == VK_NOT_READY || r == VK_ERROR_OUT_OF_DATE_KHR)
        return 1;                              /* none to be had: this frame is not shown */
    if (!vkd_ok(r, "vkAcquireNextImageKHR"))
        return 0;
    if (r == VK_SUBOPTIMAL_KHR)
        s_stale = 1;                           /* shown, and made again for the next */
    vk_pass_end();
    copy_in(img, k, rowk);
    s_got_mark[g] = vkd_mark();
    turn++;
    vkd_submit(s_got[g], s_shown[k]);
    vkr_present(s_sc, k, s_shown[k]);
    if (!s_state) {
        s_state = 1;
        window_GLOwned();
        VK_LOG("frames shown in the game window\n");
    }
    return 1;
}
