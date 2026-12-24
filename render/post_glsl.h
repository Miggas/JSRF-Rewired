/* post_glsl.h: the GLSL of what is done to a whole picture, for both backends (backend_gl.c,
 * vk_post.c): FXAA, SMAA, a plain copy (into a multisampled target), the boost effect, our menus.
 * What each is given is a uniform of its own (Vulkan: they become push constants, in the order they
 * are declared). */
#ifndef RENDER_POST_GLSL_H
#define RENDER_POST_GLSL_H
#include <stdio.h>
#include "../third_party/smaa/smaa_glsl.h"
#include "../third_party/smaa/AreaTex.h"
#include "../third_party/smaa/SearchTex.h"

/* a triangle over the whole picture, for all of them but SMAA's and the menus */
static const char *FXAA_VS =
"#version 330 core\n"
"out vec2 v_uv;\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  v_uv = p;\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"}\n";
static const char *FXAA_FS =
"#version 330 core\n"
"uniform sampler2D u_tex;\n"
"uniform vec2 u_rcp;\n"
"in vec2 v_uv;\n"
"out vec4 o_col;\n"
"float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
"void main() {\n"
"  vec4 m4 = texture(u_tex, v_uv);\n"
"  vec3 nw = texture(u_tex, v_uv + vec2(-1.0, -1.0) * u_rcp).rgb;\n"
"  vec3 ne = texture(u_tex, v_uv + vec2( 1.0, -1.0) * u_rcp).rgb;\n"
"  vec3 sw = texture(u_tex, v_uv + vec2(-1.0,  1.0) * u_rcp).rgb;\n"
"  vec3 se = texture(u_tex, v_uv + vec2( 1.0,  1.0) * u_rcp).rgb;\n"
"  float lnw = luma(nw), lne = luma(ne), lsw = luma(sw), lse = luma(se);\n"
"  float lm = luma(m4.rgb);\n"
"  float lmin = min(lm, min(min(lnw, lne), min(lsw, lse)));\n"
"  float lmax = max(lm, max(max(lnw, lne), max(lsw, lse)));\n"
"  if (lmax - lmin < max(0.0312, lmax * 0.125)) { o_col = vec4(m4.rgb, 1.0); return; }\n"
"  vec2 dir = vec2(-((lnw + lne) - (lsw + lse)), (lnw + lsw) - (lne + lse));\n"
"  float red = max((lnw + lne + lsw + lse) * 0.03125, 1.0 / 128.0);\n"
"  float rcpmin = 1.0 / (min(abs(dir.x), abs(dir.y)) + red);\n"
"  dir = clamp(dir * rcpmin, vec2(-8.0), vec2(8.0)) * u_rcp;\n"
"  vec3 a = 0.5 * (texture(u_tex, v_uv + dir * (1.0 / 3.0 - 0.5)).rgb +\n"
"                  texture(u_tex, v_uv + dir * (2.0 / 3.0 - 0.5)).rgb);\n"
"  vec3 b = a * 0.5 + 0.25 * (texture(u_tex, v_uv + dir * -0.5).rgb +\n"
"                             texture(u_tex, v_uv + dir *  0.5).rgb);\n"
"  float lb = luma(b);\n"
"  o_col = vec4((lb < lmin || lb > lmax) ? a : b, 1.0);\n"
"}\n";

/* an SMAA pass is its head, SMAA's own source (SMAA_GLSL_SRC), and its main below */
static void smaa_head(char *b, size_t n, const char *preset, int fragment)
{
    snprintf(b, n, "#version 330 core\n#define SMAA_GLSL_3 1\n"
             "#define SMAA_RT_METRICS u_metrics\n#define SMAA_PRESET_%s 1\n"
             "#define SMAA_INCLUDE_VS %d\n#define SMAA_INCLUDE_PS %d\nuniform vec4 u_metrics;\n", preset, !fragment, fragment);
}

static const char *SMAA_EDGE_VS =
"out vec2 v_uv;\n"
"out vec4 v_off[3];\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"  v_uv = p;\n"
"  SMAAEdgeDetectionVS(v_uv, v_off);\n"
"}\n";
static const char *SMAA_EDGE_FS =
"uniform sampler2D u_color;\n"
"in vec2 v_uv;\n"
"in vec4 v_off[3];\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = vec4(SMAALumaEdgeDetectionPS(v_uv, v_off, u_color), 0.0, 0.0);\n"
"}\n";
static const char *SMAA_WGT_VS =
"out vec2 v_uv;\n"
"out vec2 v_pix;\n"
"out vec4 v_off[3];\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"  v_uv = p;\n"
"  SMAABlendingWeightCalculationVS(v_uv, v_pix, v_off);\n"
"}\n";
static const char *SMAA_WGT_FS =
"uniform sampler2D u_edges;\n"
"uniform sampler2D u_area;\n"
"uniform sampler2D u_search;\n"
"in vec2 v_uv;\n"
"in vec2 v_pix;\n"
"in vec4 v_off[3];\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = SMAABlendingWeightCalculationPS(v_uv, v_pix, v_off, u_edges, u_area, u_search, vec4(0.0));\n"
"}\n";
static const char *SMAA_NB_VS =
"out vec2 v_uv;\n"
"out vec4 v_off;\n"
"void main() {\n"
"  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
"  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
"  v_uv = vec2(p.x, 1.0 - p.y);\n"
"  SMAANeighborhoodBlendingVS(v_uv, v_off);\n"
"}\n";
static const char *SMAA_NB_FS =
"uniform sampler2D u_color;\n"
"uniform sampler2D u_blend;\n"
"in vec2 v_uv;\n"
"in vec4 v_off;\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = SMAANeighborhoodBlendingPS(v_uv, v_off, u_color, u_blend);\n"
"}\n";

/* a picture into a target of any size and sample count */
static const char *MS_UP_FS =
"#version 330 core\n"
"uniform sampler2D u_tex;\n"
"in vec2 v_uv;\n"
"out vec4 o_col;\n"
"void main() {\n"
"  o_col = texture(u_tex, v_uv);\n"
"}\n";

/* the new boost effect (v312e; see boost_fx.h) */
static const char *BOOST_FS =
"#version 330 core\n"
"uniform sampler2D u_tex;\n"
"uniform float u_s;\n"          /* strength 0..1 (fades in and out) */
"uniform float u_t;\n"          /* seconds, for the speed lines */
"uniform vec2 u_c;\n"           /* the clear centre (texture coordinates) */
"uniform float u_aspect;\n"     /* width / height as shown */
"in vec2 v_uv;\n"
"out vec4 o_col;\n"
"float hash(float n) { return fract(sin(n) * 43758.5453); }\n"
"void main() {\n"
"  vec2 d = v_uv - u_c;\n"
"  vec2 da = vec2(d.x * u_aspect, d.y);\n"
"  float r = length(da);\n"
"  float k = smoothstep(0.16, 0.72, r) * u_s;\n"
"  vec3 acc = vec3(0.0);\n"
"  for (int i = 0; i < 14; i++) {\n"
"    float f = float(i) / 13.0;\n"
"    acc += texture(u_tex, u_c + d * (1.0 - k * 0.14 * f)).rgb;\n"
"  }\n"
"  vec3 col = acc / 14.0;\n"
"  float a = atan(da.y, da.x) / 6.2831853 + 0.5;\n"
"  float n = a * 220.0;\n"
"  float seg = floor(n);\n"
"  float tick = floor(u_t * 24.0);\n"
"  float on = step(0.86, hash(seg * 1.731 + tick * 17.13));\n"
"  float thin = 1.0 - smoothstep(0.08, 0.38, abs(fract(n) - 0.5));\n"
"  float r0 = 0.30 + 0.30 * hash(seg * 3.117 + tick * 5.71);\n"
"  float along = smoothstep(r0, r0 + 0.18, r);\n"
"  float line = on * thin * along * u_s;\n"
"  col = mix(col, vec3(1.0), clamp(line * 0.55, 0.0, 1.0));\n"
"  o_col = vec4(col, texture(u_tex, v_uv).a);\n"
"}\n";

/* our menus over the frame (overlay.h) */
static const char *OV_VS =
    "#version 330 core\n"
    "layout(location = 0) in vec2 p;\n"
    "layout(location = 1) in vec4 c;\n"
    "layout(location = 2) in vec2 t;\n"
    "uniform vec3 vp;\n"   /* width, height, 1 or -1 (DXGI: upside down) */
    "out vec4 vc;\n"
    "out vec2 vt;\n"
    "void main() { gl_Position = vec4(p.x / vp.x * 2.0 - 1.0, (1.0 - p.y / vp.y * 2.0) * vp.z, 0.0, 1.0); vc = c; vt = t; }\n";
static const char *OV_FS =
    "#version 330 core\n"
    "in vec4 vc;\n"
    "in vec2 vt;\n"
    "uniform sampler2D tex;\n"
    "out vec4 o;\n"
    "void main() { o = vt.x < 0.0 ? vc : vec4(vc.rgb, vc.a * texture(tex, vt).r); }\n";

#endif
