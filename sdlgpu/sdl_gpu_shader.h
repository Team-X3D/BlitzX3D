#ifndef SDL_GPU_SHADER_H
#define SDL_GPU_SHADER_H

#include <SDL3/SDL_gpu.h>
#include <vector>

#ifdef _WIN32
#define SDLSHADER_API __stdcall
#else
#define SDLSHADER_API
#endif

namespace sdlgpu {

struct GpuShader;

GpuShader* SDLSHADER_API CreateShaderFromFile(SDL_GPUDevice* dev, const char* path, const char* vsEntry, const char* psEntry, const char* includeDir);
GpuShader* SDLSHADER_API CreateShaderFromSource(SDL_GPUDevice* dev, const char* source, const char* vsEntry, const char* psEntry, const char* includeDir);
void SDLSHADER_API ReleaseShader(SDL_GPUDevice* dev, GpuShader* shader);
void SDLSHADER_API ReleaseAllShaders(SDL_GPUDevice* dev);
const char* SDLSHADER_API ShaderError();

bool SDLSHADER_API ShaderSetFloat(GpuShader* s, const char* name, float value);
bool SDLSHADER_API ShaderSetVector(GpuShader* s, const char* name, const float value[4]);
bool SDLSHADER_API ShaderSetMatrix(GpuShader* s, const char* name, const float value[16]);
bool SDLSHADER_API ShaderSetTexture(GpuShader* s, const char* name, SDL_GPUTexture* tex);
void SDLSHADER_API ShaderSetTextureAll(GpuShader* s, SDL_GPUTexture* tex);

struct ShaderUniformData {
	struct Entry {
		unsigned binding = 0;
		bool fragment = false;
		std::vector<unsigned char> data;
	};
	std::vector<Entry> entries;
};

bool SDLSHADER_API CaptureShaderUniforms(GpuShader* s, ShaderUniformData& out);
void SDLSHADER_API PushCapturedUniforms(const ShaderUniformData& d, SDL_GPUCommandBuffer* cmds);

struct FxSamplerInfo {
	const char* name;
	const char* texture;
	unsigned stage;
};

unsigned SDLSHADER_API ShaderFxSamplerCount(GpuShader* s);
bool SDLSHADER_API ShaderFxSampler(GpuShader* s, unsigned index, FxSamplerInfo* out);
const char* SDLSHADER_API ShaderSemanticParam(GpuShader* s, const char* semantic);
bool SDLSHADER_API ShaderSetTextureIndex(GpuShader* s, unsigned index, SDL_GPUTexture* tex);
bool SDLSHADER_API ShaderHasUniform(GpuShader* s, unsigned binding, bool fragment);
bool SDLSHADER_API ShaderUsesEngineVertexUniforms(GpuShader* s);

SDL_GPUGraphicsPipeline* SDLSHADER_API ShaderPipeline(GpuShader* s, SDL_GPUDevice* dev, int colorFormat, int depthFormat, int blend, int zMode, int cull, bool wireframe, int samples, bool skinned);
void SDLSHADER_API ShaderPushUniforms(GpuShader* s, SDL_GPUCommandBuffer* cmds);
void SDLSHADER_API ShaderBindTextures(GpuShader* s, SDL_GPUDevice* dev, SDL_GPURenderPass* pass);

}

#endif
