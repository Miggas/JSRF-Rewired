/* vk_glsl.cpp: the renderer's GLSL made into SPIR-V (vk.h, vkg_spirv), with glslang.
 *
 * The shaders are the ones OpenGL gets. What Vulkan wants said and they leave out is added here:
 *  - a place for every name. Constant blocks are set 0, a binding for each slot (RB_CB_*); samplers
 *    are set 1, their texture slot (u_s0..3, then u_c0..3); what the vertex shader hands on gets a
 *    location by its name, the same one in both stages.
 *  - depth. A position's z runs -w..w in OpenGL and 0..w in Vulkan: main is called under another
 *    name, and z moved after it. */
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Include/intermediate.h>
#include <glslang/MachineIndependent/localintermediate.h>
#include <SPIRV/GlslangToSpv.h>
#include "vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

namespace {

const char *const BLOCKS[] = { "VsConst", "FfXform", "FfLight", "VsDraw", "PsDraw" };      /* RB_CB_* */
const char *const SAMPLERS[] = { "u_s0", "u_s1", "u_s2", "u_s3", "u_c0", "u_c1", "u_c2", "u_c3" };

template <int N> int index_of(const char *const (&names)[N], const char *s)
{
	for (int i = 0; i < N; i++)
		if (!strcmp(names[i], s)) return i;
	return -1;
}

/* post_glsl.h's: a set of three textures, and their loose uniforms gathered as push constants */
const char *const LOOSE = "Loose";
const struct { const char *name; int slot; } POST_SAMPLERS[] = { { "u_tex", 0 }, { "u_color", 0 }, { "u_edges", 0 },
	{ "tex", 0 }, { "u_area", 1 }, { "u_blend", 1 }, { "u_search", 2 } };

/* gl_ClipDistance and the like, or the block they are in */
bool built_in(const glslang::TType &t) { return t.isBuiltIn() || t.isStruct(); }

class Places : public glslang::TIntermTraverser {
public:
	struct Varying { std::string name; int location; };
	std::vector<Varying> varyings;
	int locations = 0;                       /* taken so far */
	bool post = false;
	std::string unknown;
	EShLanguage stage = EShLangVertex;

	void place_post(glslang::TQualifier &q, const char *name)
	{
		if (!strcmp(name, LOOSE)) {
			q.layoutPushConstant = true;
			q.layoutSet = glslang::TQualifier::layoutSetEnd;
			q.layoutBinding = glslang::TQualifier::layoutBindingEnd;
			return;
		}
		for (const auto &p : POST_SAMPLERS)
			if (!strcmp(p.name, name)) { q.layoutSet = 0; q.layoutBinding = (unsigned)p.slot; return; }
		unknown = name;
	}

	void visitSymbol(glslang::TIntermSymbol *sy) override
	{
		glslang::TQualifier &q = sy->getWritableType().getQualifier();
		const bool out = q.storage == glslang::EvqVaryingOut, in = q.storage == glslang::EvqVaryingIn;
		if (q.storage == glslang::EvqUniform) {
			const char *name = sy->getAccessName().c_str();
			if (post) { place_post(q, name); return; }
			const int b = index_of(BLOCKS, name), s = index_of(SAMPLERS, name);
			if (b < 0 && s < 0) { unknown = name; return; }
			q.layoutSet = b >= 0 ? 0 : 1;
			q.layoutBinding = b >= 0 ? b : s;
		} else if ((stage == EShLangVertex ? out : in) && !built_in(sy->getType())) {
			const std::string name = sy->getName().c_str();
			size_t i = 0;
			while (i < varyings.size() && varyings[i].name != name) i++;
			if (i == varyings.size()) {
				varyings.push_back({ name, locations });
				locations += glslang::TIntermediate::computeTypeLocationSize(sy->getType(), stage);
			}
			q.layoutLocation = (unsigned)varyings[i].location;
		} else if (stage == EShLangFragment && out && !built_in(sy->getType())) {
			q.layoutLocation = 0;                /* the one colour */
		}
	}
};

const char *const Z_HEAD = "#define main rb_gl_main_\n";
const char *const Z_TAIL = "\n#undef main\nvoid main() { rb_gl_main_();"
                           " gl_Position.z = 0.5 * (gl_Position.z + gl_Position.w); }\n";

bool parse(glslang::TShader &sh, const char *const *text, int n, const char *preamble, bool post)
{
	const EShMessages rules = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
	sh.setStrings(text, n);
	sh.setPreamble(preamble);
	sh.setEnvInput(glslang::EShSourceGlsl, sh.getStage(), glslang::EShClientVulkan, 100);
	sh.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_3);
	sh.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_6);
	if (post) {                              /* uniforms outside a block, gl_VertexID */
		sh.setEnvInputVulkanRulesRelaxed();
		sh.setGlobalUniformBlockName(LOOSE);
	}
	sh.setAutoMapLocations(true);            /* (missing places are no error: Places gives them) */
	sh.setAutoMapBindings(true);
	if (sh.parse(GetDefaultResources(), 330, ECoreProfile, false, false, rules))
		return true;
	VK_LOG("%s shader failed to compile:\n%.3000s\n", sh.getStage() == EShLangVertex ? "vertex" : "fragment", sh.getInfoLog());
	return false;
}

bool take(const std::vector<unsigned> &v, uint32_t **code, uint32_t *words)
{
	*words = (uint32_t)v.size();
	*code = (uint32_t *)malloc(v.size() * 4);
	if (!*code || v.empty()) return false;
	memcpy(*code, v.data(), v.size() * 4);
	return true;
}

}

extern "C" int vkg_spirv(const char *vsrc, const char *fsrc, const char *defs, int post, uint32_t *code[2], uint32_t words[2])
{
	static const bool started = glslang::InitializeProcess();
	const EShMessages rules = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
	const std::string vdefs = std::string(defs ? defs : "") + Z_HEAD;
	const char *vtext[2] = { vsrc, Z_TAIL };
	glslang::TShader vs(EShLangVertex), fs(EShLangFragment);
	glslang::TProgram pr;
	glslang::SpvOptions opt;
	code[0] = code[1] = NULL;
	if (!started || !parse(vs, vtext, 2, vdefs.c_str(), post) || !parse(fs, &fsrc, 1, defs ? defs : "", post))
		return 0;
	pr.addShader(&vs);
	pr.addShader(&fs);
	if (!pr.link(rules)) {
		VK_LOG("shader program failed to link:\n%.3000s\n", pr.getInfoLog());
		return 0;
	}
	Places places;                           /* (in the program's memory: made once it is the current one) */
	places.post = post != 0;
	bool ok = true;
	for (int i = 0; i < 2 && ok; i++) {
		const EShLanguage stage = i ? EShLangFragment : EShLangVertex;
		std::vector<unsigned> v;
		places.stage = stage;
		pr.getIntermediate(stage)->getTreeRoot()->traverse(&places);
		if (!places.unknown.empty()) {
			VK_LOG("a shader has a uniform with no slot: %s\n", places.unknown.c_str());
			ok = false;
			break;
		}
		opt.disableOptimizer = true;
		glslang::GlslangToSpv(*pr.getIntermediate(stage), v, &opt);
		ok = take(v, &code[i], &words[i]);
	}
	if (!ok) {
		free(code[0]); free(code[1]);
		code[0] = code[1] = NULL;
	}
	return ok;
}
