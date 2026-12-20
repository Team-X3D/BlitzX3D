#ifndef SDL_GPU_TEXT_H
#define SDL_GPU_TEXT_H

#include "sdl_gpu_shader.h"

struct SDL_GPUDevice;
struct SDL_Window;
struct SDL_GPURenderPass;
struct SDL_GPUCommandBuffer;
struct SDL_GPUTexture;

class sdlCanvas;

namespace sdlgpu {

struct GpuShader;

struct TextQuad {
	float destX = 0.0f;
	float destY = 0.0f;
	float destW = 0.0f;
	float destH = 0.0f;
	float srcX = 0.0f;
	float srcY = 0.0f;
	float srcW = 0.0f;
	float srcH = 0.0f;
	unsigned color = 0xffffffff;
};

bool QueueTextQuads(SDL_GPUDevice* dev, ::sdlCanvas* target, ::sdlCanvas* atlas, bool smooth, unsigned canvasW, unsigned canvasH, const TextQuad* quads, unsigned count);
bool QueueTextSolid(SDL_GPUDevice* dev, ::sdlCanvas* target, unsigned canvasW, unsigned canvasH, float dx, float dy, float dw, float dh, unsigned color);
bool QueueRectFilled(SDL_GPUDevice* dev, ::sdlCanvas* target, unsigned canvasW, unsigned canvasH, float x, float y, float w, float h, unsigned color);
bool QueueRectOutline(SDL_GPUDevice* dev, ::sdlCanvas* target, unsigned canvasW, unsigned canvasH, float x, float y, float w, float h, unsigned color);
bool QueueSpriteQuad(SDL_GPUDevice* dev, ::sdlCanvas* target, SDL_GPUTexture* tex, bool smooth, unsigned canvasW, unsigned canvasH, unsigned texW, unsigned texH, const TextQuad* quad);
bool QueueEffectQuad(SDL_GPUDevice* dev, ::sdlCanvas* target, GpuShader* shader, const ShaderUniformData& uniforms, SDL_GPUTexture* tex, unsigned canvasW, unsigned canvasH, const TextQuad* quad, unsigned texW, unsigned texH, bool blend);
void QueueBackbufferClear(SDL_GPUDevice* dev, unsigned argb);
bool TakeBackbufferClear(unsigned* argb);
bool HasPendingText();
bool PreparePendingText(SDL_GPUDevice* dev, SDL_GPUCommandBuffer* cmds);
void DrawPendingText(SDL_GPUDevice* dev, SDL_GPUCommandBuffer* cmds, SDL_Window* win, SDL_GPURenderPass* pass);
bool PrepareBackbufferText(SDL_GPUDevice* dev, SDL_GPUCommandBuffer* cmds);
void DrawPreparedText(SDL_GPUDevice* dev, SDL_GPUCommandBuffer* cmds, SDL_GPURenderPass* pass, int format);
void DiscardBackbufferText();
bool FlushPendingTextToCanvas(SDL_GPUDevice* dev, ::sdlCanvas* canvas);
bool FlushPendingTextTargets(SDL_GPUDevice* dev);
void SetActiveCanvasTarget(SDL_GPUDevice* dev, ::sdlCanvas* canvas);
bool IsActiveCanvasTarget(::sdlCanvas* canvas);
void ClearPendingText();
void InvalidateTextAtlas(::sdlCanvas* atlas);
void InvalidatePendingTexture(SDL_GPUTexture* tex);
void TeardownText();

}

#endif
