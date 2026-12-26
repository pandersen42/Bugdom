// RENDERER GPU.C
// SDL_GPU renderer. See Renderer.c for the OpenGL renderer.
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// This reproduces the parts of the fixed-function OpenGL pipeline that the game needs.
//
// The game expects OpenGL's immediate style: it changes textures, matrices and viewports between
// calls to Render_FlushQueue, and it may free its meshes right after. So, Render_FlushQueue copies
// all it needs into a list of draw commands. Render_EndFrame then uploads all vertices at once and
// draws the entire frame in a single render pass.


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"
#include "renderer_internal.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>


#pragma mark -

/****************************/
/*    SHADERS               */
/****************************/

// Structs in the shader source must match DrawUniforms, LightUniforms and FogUniforms below.

#define MSL(...) #__VA_ARGS__

static const char kShaderSource[] =
"#include <metal_stdlib>\n"
"using namespace metal;\n"
MSL(
	struct VertexIn
	{
		float3 position [[attribute(0)]];
		float3 normal   [[attribute(1)]];
		float2 uv       [[attribute(2)]];
		float4 color    [[attribute(3)]];
	};

	struct VertexOut
	{
		float4 position [[position]];
		float4 color;
		float2 uv;
		float  eyeDistance;
	};

	struct DrawUniforms
	{
		float4x4 objectToClip;
		float4   normalToEye[3];
		float4   eyeZ;
		float4   color;
		float4   isLit;
	};

	struct LightUniforms
	{
		float4 ambient;
		float4 directionToLight[4];
		float4 color[4];
	};

	struct FogUniforms
	{
		float4 color;
		float  start;
		float  end;
		float  enabled;
		float  padding;
	};

	vertex VertexOut VertexMain(
		VertexIn in [[stage_in]],
		constant DrawUniforms& draw [[buffer(0)]],
		constant LightUniforms& lights [[buffer(1)]])
	{
		VertexOut out;

		out.position = draw.objectToClip * float4(in.position, 1);
		out.eyeDistance = abs(dot(draw.eyeZ, float4(in.position, 1)));
		out.uv = in.uv;

		float4 color = in.color * draw.color;

		if (draw.isLit.x != 0)
		{
			float3 normal = normalize(
				in.normal.x * draw.normalToEye[0].xyz +
				in.normal.y * draw.normalToEye[1].xyz +
				in.normal.z * draw.normalToEye[2].xyz);

			float3 light = lights.ambient.rgb;
			for (int i = 0; i < 4; i++)
				light += lights.color[i].rgb * max(0.0, dot(normal, lights.directionToLight[i].xyz));

			color.rgb *= light;
		}

		out.color = saturate(color);
		return out;
	}

	static float4 Shade(VertexOut in, texture2d<float> tex, sampler samp, constant FogUniforms& fog)
	{
		float4 color = in.color * tex.sample(samp, in.uv);

		if (fog.enabled != 0)
		{
			float visibility = saturate((fog.end - in.eyeDistance) / (fog.end - fog.start));
			color.rgb = mix(fog.color.rgb, color.rgb, visibility);
		}

		return color;
	}

	fragment float4 FragmentMain(
		VertexOut in [[stage_in]],
		texture2d<float> tex [[texture(0)]],
		sampler samp [[sampler(0)]],
		constant FogUniforms& fog [[buffer(0)]])
	{
		return Shade(in, tex, samp, fog);
	}

	fragment float4 FragmentAlphaTest(
		VertexOut in [[stage_in]],
		texture2d<float> tex [[texture(0)]],
		sampler samp [[sampler(0)]],
		constant FogUniforms& fog [[buffer(0)]])
	{
		float4 color = Shade(in, tex, samp, fog);
		if (color.a <= 0.4999)
			discard_fragment();
		return color;
	}
);


#pragma mark -

/****************************/
/*    TYPES                 */
/****************************/

typedef struct GPUVertex
{
	TQ3Point3D				position;
	TQ3Vector3D				normal;
	TQ3Param2D				uv;
	TQ3ColorRGBA			color;
} GPUVertex;

typedef struct DrawUniforms
{
	TQ3Matrix4x4			objectToClip;
	float					normalToEye[3][4];	// 3x3 matrix; doesn't preserve the length of normals
	float					eyeZ[4];			// dot with an object-space point to get its Z in eye space
	TQ3ColorRGBA			color;
	float					isLit[4];
} DrawUniforms;

typedef struct LightUniforms
{
	float					ambient[4];
	float					directionToLight[MAX_FILL_LIGHTS][4];	// in eye space
	float					color[MAX_FILL_LIGHTS][4];
} LightUniforms;

typedef struct FogUniforms
{
	TQ3ColorRGBA			color;
	float					start;
	float					end;
	float					enabled;
	float					padding;
} FogUniforms;

SDL_COMPILE_TIME_ASSERT(GPUVertexSize, sizeof(GPUVertex) == 48);
SDL_COMPILE_TIME_ASSERT(DrawUniformsSize, sizeof(DrawUniforms) == 160);
SDL_COMPILE_TIME_ASSERT(LightUniformsSize, sizeof(LightUniforms) == 144);		// the shader assumes 4 lights
SDL_COMPILE_TIME_ASSERT(FogUniformsSize, sizeof(FogUniforms) == 32);

typedef enum
{
	kBlend_Opaque,
	kBlend_DepthOnly,
	kBlend_Alpha,
	kBlend_Additive,
	NUM_BLEND_MODES
} BlendMode;

typedef struct PipelineKey
{
	BlendMode				blend;
	SDL_GPUCullMode			cull;
	bool					depthWrite;
	bool					alphaTest;
	bool					lines;
	bool					wireframe;
} PipelineKey;

#define MAX_PIPELINES (NUM_BLEND_MODES * 3 * 2 * 2 * 2 * 2)

typedef struct GPUTextureSlot
{
	SDL_GPUTexture*			texture;			// NULL if this slot is free
	SDL_GPUSampler*			sampler;
	bool					isOpaque;			// ignore alpha in source pixels
} GPUTextureSlot;

typedef struct DrawCommand
{
	PipelineKey				pipeline;
	SDL_GPUTexture*			texture;
	SDL_GPUSampler*			sampler;
	SDL_GPUViewport			viewport;
	DrawUniforms			uniforms;
	bool					fog;
	uint32_t				firstIndex;
	uint32_t				numIndices;
	uint32_t				firstVertex;
} DrawCommand;

// Array that grows as needed
typedef struct GrowableArray
{
	void*					items;
	size_t					itemSize;
	int						count;
	int						capacity;
} GrowableArray;

// GPU buffer that is filled anew at every frame
typedef struct StreamBuffer
{
	SDL_GPUBuffer*			buffer;
	SDL_GPUTransferBuffer*	transfer;
	uint32_t				capacity;
} StreamBuffer;

// Location of a mesh in the frame's vertex and index arrays
typedef struct GeometryLocation
{
	uint32_t				firstIndex;
	uint32_t				firstVertex;
	bool					isValid;
} GeometryLocation;


#pragma mark -

/****************************/
/*    VARIABLES             */
/****************************/

// Submit pending texture uploads once they reach this size, so that loading a level doesn't use too much memory.
#define MAX_PENDING_UPLOAD_BYTES (16 * 1024 * 1024)

static SDL_GPUDevice*			gDevice = NULL;
static SDL_GPUShader*			gVertexShader = NULL;
static SDL_GPUShader*			gFragmentShaders[2];					// [alpha test]
static SDL_GPUGraphicsPipeline*	gPipelines[MAX_PIPELINES];
static SDL_GPUSampler*			gSamplers[2][2][2];						// [linear][clamp U][clamp V]

static SDL_GPUTextureFormat		gColorFormat;
static SDL_GPUTextureFormat		gDepthFormat;
static SDL_GPUSampleCount		gSampleCount;
static SDL_GPUTexture*			gDepthTarget = NULL;
static SDL_GPUTexture*			gMultisampleTarget = NULL;				// NULL if antialiasing is off
static uint32_t					gTargetWidth = 0;
static uint32_t					gTargetHeight = 0;

static SDL_GPUTexture*			gWhiteTexture = NULL;
static GrowableArray			gTextureSlots = { .itemSize = sizeof(GPUTextureSlot) };	// texture name N is in slot N-1
static GrowableArray			gTexturesToRelease = { .itemSize = sizeof(SDL_GPUTexture*) };

static SDL_GPUCommandBuffer*	gUploadCommandBuffer = NULL;			// NULL if there are no pending texture uploads
static SDL_GPUCopyPass*			gUploadCopyPass = NULL;
static uint32_t					gPendingUploadBytes = 0;

static StreamBuffer				gVertexBuffer;
static StreamBuffer				gIndexBuffer;

		/* CURRENT FRAME */

static GrowableArray			gVertices = { .itemSize = sizeof(GPUVertex) };
static GrowableArray			gIndices = { .itemSize = sizeof(uint32_t) };
static GrowableArray			gCommands = { .itemSize = sizeof(DrawCommand) };
static GeometryLocation			gDeferredGeometry[MESHQUEUE_MAX_SIZE];

		/* RENDERER STATE */

static const TQ3Matrix4x4		kIdentityMatrix = { .value = { {1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1} } };

static SDL_FColor				gClearColor = {0,0,0,1};
static SDL_GPUViewport			gViewport;
static TQ3Matrix4x4				gProjection;							// already converted to SDL_GPU's clip space
static TQ3Matrix4x4				gWorldToEye;
static TQ3Matrix4x4				gBackupProjection;						// 3D matrices are kept here while in 2D mode
static TQ3Matrix4x4				gBackupWorldToEye;
static bool						gIs2D = false;

static bool						gSceneHasFog = false;
static FogUniforms				gFog;

static int						gNumFillLights = 0;
static TQ3Vector3D				gFillLightDirections[MAX_FILL_LIGHTS];
static LightUniforms			gLights = { .ambient = {.2f, .2f, .2f, 1} };		// same default as OpenGL

#if RENDERER_DEBUG_DRAW
static bool						gWireframe = false;
#endif


#pragma mark -

/****************************/
/*    HELPERS               */
/****************************/

static void DoFatalGPUError(const char* what)
{
	static char alertbuf[1024];
	SDL_snprintf(alertbuf, sizeof(alertbuf), "%s failed.\n%s", what, SDL_GetError());
	DoFatalAlert(alertbuf);
}

#define GPU_ASSERT(condition, what) do { if (!(condition)) DoFatalGPUError(what); } while(0)

// Adds uninitialized items to the array and returns a pointer to the first one.
// The pointer is valid until the next call.
static void* AddItems(GrowableArray* array, int numItems)
{
	int newCount = array->count + numItems;

	if (newCount > array->capacity)
	{
		int newCapacity = SDL_max(newCount, SDL_max(256, array->capacity * 2));
		void* newItems = SDL_realloc(array->items, newCapacity * array->itemSize);
		GAME_ASSERT(newItems);
		array->items = newItems;
		array->capacity = newCapacity;
	}

	void* firstNewItem = (char*) array->items + array->count * array->itemSize;
	array->count = newCount;
	return firstNewItem;
}

static void FreeArray(GrowableArray* array)
{
	SDL_free(array->items);
	array->items = NULL;
	array->count = 0;
	array->capacity = 0;
}


#pragma mark -

/****************************/
/*    DEVICE                */
/****************************/

static SDL_GPUShader* CreateShader(const char* entryPoint, SDL_GPUShaderStage stage)
{
	bool isVertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;

	SDL_GPUShaderCreateInfo info =
	{
		.code					= (const Uint8*) kShaderSource,
		.code_size				= sizeof(kShaderSource),
		.entrypoint				= entryPoint,
		.format					= SDL_GPU_SHADERFORMAT_MSL,
		.stage					= stage,
		.num_samplers			= isVertex ? 0 : 1,
		.num_uniform_buffers	= isVertex ? 2 : 1,
	};

	SDL_GPUShader* shader = SDL_CreateGPUShader(gDevice, &info);
	GPU_ASSERT(shader, "SDL_CreateGPUShader");
	return shader;
}

static SDL_GPUTexture* CreateRenderTarget(
		SDL_GPUTextureFormat format,
		SDL_GPUTextureUsageFlags usage,
		uint32_t width,
		uint32_t height)
{
	SDL_GPUTextureCreateInfo info =
	{
		.type					= SDL_GPU_TEXTURETYPE_2D,
		.format					= format,
		.usage					= usage,
		.width					= width,
		.height					= height,
		.layer_count_or_depth	= 1,
		.num_levels				= 1,
		.sample_count			= gSampleCount,
	};

	SDL_GPUTexture* texture = SDL_CreateGPUTexture(gDevice, &info);
	GPU_ASSERT(texture, "SDL_CreateGPUTexture");
	return texture;
}

static void ReleaseRenderTargets(void)
{
	SDL_ReleaseGPUTexture(gDevice, gDepthTarget);			// it's fine to release NULL
	SDL_ReleaseGPUTexture(gDevice, gMultisampleTarget);
	gDepthTarget = NULL;
	gMultisampleTarget = NULL;
	gTargetWidth = 0;
	gTargetHeight = 0;
}

static void ResizeRenderTargets(uint32_t width, uint32_t height)
{
	if (gDepthTarget && gTargetWidth == width && gTargetHeight == height)
		return;

	ReleaseRenderTargets();

	gDepthTarget = CreateRenderTarget(gDepthFormat, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height);

	if (gSampleCount != SDL_GPU_SAMPLECOUNT_1)
		gMultisampleTarget = CreateRenderTarget(gColorFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height);

	gTargetWidth = width;
	gTargetHeight = height;
}

static SDL_GPUTextureFormat ChooseDepthFormat(void)
{
	static const SDL_GPUTextureFormat kCandidates[] =
	{
		SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
		SDL_GPU_TEXTUREFORMAT_D24_UNORM,
	};

	for (int i = 0; i < (int) SDL_arraysize(kCandidates); i++)
	{
		if (SDL_GPUTextureSupportsFormat(gDevice, kCandidates[i], SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
			return kCandidates[i];
	}

	return SDL_GPU_TEXTUREFORMAT_D16_UNORM;					// always supported
}

static SDL_GPUSampleCount ChooseSampleCount(void)
{
	// Levels are 0 (off), 1 (2x), 2 (4x) and 3 (8x), just like SDL_GPUSampleCount
	int level = SDL_clamp(gCurrentAntialiasingLevel, (int) SDL_GPU_SAMPLECOUNT_1, (int) SDL_GPU_SAMPLECOUNT_8);

	while (level > SDL_GPU_SAMPLECOUNT_1
		&& !(SDL_GPUTextureSupportsSampleCount(gDevice, gColorFormat, (SDL_GPUSampleCount) level)
			&& SDL_GPUTextureSupportsSampleCount(gDevice, gDepthFormat, (SDL_GPUSampleCount) level)))
	{
		level--;
	}

	return (SDL_GPUSampleCount) level;
}

void Render_CreateContext(void)
{
#if _DEBUG
	const bool debugMode = true;
#else
	const bool debugMode = false;
#endif

	gDevice = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL, debugMode, NULL);
	GPU_ASSERT(gDevice, "SDL_CreateGPUDevice");

	bool didClaimWindow = SDL_ClaimWindowForGPUDevice(gDevice, gSDLWindow);
	GPU_ASSERT(didClaimWindow, "SDL_ClaimWindowForGPUDevice");

	gColorFormat = SDL_GetGPUSwapchainTextureFormat(gDevice, gSDLWindow);
	gDepthFormat = ChooseDepthFormat();
	gSampleCount = ChooseSampleCount();

	gVertexShader		= CreateShader("VertexMain", SDL_GPU_SHADERSTAGE_VERTEX);
	gFragmentShaders[0]	= CreateShader("FragmentMain", SDL_GPU_SHADERSTAGE_FRAGMENT);
	gFragmentShaders[1]	= CreateShader("FragmentAlphaTest", SDL_GPU_SHADERSTAGE_FRAGMENT);

	for (int linear = 0; linear < 2; linear++)
	for (int clampU = 0; clampU < 2; clampU++)
	for (int clampV = 0; clampV < 2; clampV++)
	{
		SDL_GPUSamplerCreateInfo info =
		{
			.min_filter		= linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST,
			.mag_filter		= linear ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST,
			.mipmap_mode	= SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
			.address_mode_u	= clampU ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
			.address_mode_v	= clampV ? SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE : SDL_GPU_SAMPLERADDRESSMODE_REPEAT,
			.address_mode_w	= SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
		};
		gSamplers[linear][clampU][clampV] = SDL_CreateGPUSampler(gDevice, &info);
		GPU_ASSERT(gSamplers[linear][clampU][clampV], "SDL_CreateGPUSampler");
	}

	// Untextured meshes are drawn with this texture
	static const uint32_t whitePixel = 0xFFFFFFFF;
	RendererTextureName whiteTextureName = Render_LoadTexture(
			kRendererTextureFormat_RGBA, 1, 1, kRendererPixelFormat_RGBA8, &whitePixel, kRendererTextureFlags_None);
	gWhiteTexture = ((GPUTextureSlot*) gTextureSlots.items)[whiteTextureName - 1].texture;

	gProjection = kIdentityMatrix;
	gWorldToEye = kIdentityMatrix;
}

static void ReleaseStreamBuffer(StreamBuffer* stream)
{
	SDL_ReleaseGPUBuffer(gDevice, stream->buffer);
	SDL_ReleaseGPUTransferBuffer(gDevice, stream->transfer);
	SDL_zerop(stream);
}

static void FlushTextureUploads(void)
{
	if (!gUploadCommandBuffer)
		return;

	SDL_EndGPUCopyPass(gUploadCopyPass);
	bool didSubmit = SDL_SubmitGPUCommandBuffer(gUploadCommandBuffer);

	gUploadCommandBuffer = NULL;
	gUploadCopyPass = NULL;
	gPendingUploadBytes = 0;

	GPU_ASSERT(didSubmit, "SDL_SubmitGPUCommandBuffer");
}

static void ReleaseDeletedTextures(void)
{
	SDL_GPUTexture** textures = (SDL_GPUTexture**) gTexturesToRelease.items;

	for (int i = 0; i < gTexturesToRelease.count; i++)
		SDL_ReleaseGPUTexture(gDevice, textures[i]);

	gTexturesToRelease.count = 0;
}

void Render_DeleteContext(void)
{
	if (!gDevice)
		return;

	FlushTextureUploads();
	SDL_WaitForGPUIdle(gDevice);

	ReleaseDeletedTextures();
	for (int i = 0; i < gTextureSlots.count; i++)
		SDL_ReleaseGPUTexture(gDevice, ((GPUTextureSlot*) gTextureSlots.items)[i].texture);
	gWhiteTexture = NULL;

	ReleaseRenderTargets();
	ReleaseStreamBuffer(&gVertexBuffer);
	ReleaseStreamBuffer(&gIndexBuffer);

	for (int i = 0; i < MAX_PIPELINES; i++)
	{
		if (gPipelines[i])
			SDL_ReleaseGPUGraphicsPipeline(gDevice, gPipelines[i]);
		gPipelines[i] = NULL;
	}

	for (int i = 0; i < 8; i++)
		SDL_ReleaseGPUSampler(gDevice, gSamplers[i >> 2][(i >> 1) & 1][i & 1]);
	SDL_zeroa(gSamplers);

	SDL_ReleaseGPUShader(gDevice, gVertexShader);
	SDL_ReleaseGPUShader(gDevice, gFragmentShaders[0]);
	SDL_ReleaseGPUShader(gDevice, gFragmentShaders[1]);

	SDL_ReleaseWindowFromGPUDevice(gDevice, gSDLWindow);
	SDL_DestroyGPUDevice(gDevice);
	gDevice = NULL;

	FreeArray(&gTextureSlots);
	FreeArray(&gTexturesToRelease);
	FreeArray(&gVertices);
	FreeArray(&gIndices);
	FreeArray(&gCommands);
}

const char* Render_GetInfoString(void)
{
	static char infoString[64];
	SDL_snprintf(infoString, sizeof(infoString), "SDL_GPU, %s", SDL_GetGPUDeviceDriver(gDevice));
	return infoString;
}

void Render_SetVSync(bool enable)
{
	static SDL_GPUPresentMode currentMode = SDL_GPU_PRESENTMODE_VSYNC;		// SDL's default

	SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;

	if (!enable && SDL_WindowSupportsGPUPresentMode(gDevice, gSDLWindow, SDL_GPU_PRESENTMODE_IMMEDIATE))
		mode = SDL_GPU_PRESENTMODE_IMMEDIATE;

	if (mode != currentMode)
	{
		if (SDL_SetGPUSwapchainParameters(gDevice, gSDLWindow, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode))
			currentMode = mode;
		else
			SDL_Log("Couldn't change vsync: %s", SDL_GetError());
	}
}


#pragma mark -

/****************************/
/*    PIPELINES             */
/****************************/

static SDL_GPUGraphicsPipeline* CreatePipeline(const PipelineKey* key)
{
	static const SDL_GPUVertexBufferDescription kVertexBuffer =
	{
		.slot		= 0,
		.pitch		= sizeof(GPUVertex),
		.input_rate	= SDL_GPU_VERTEXINPUTRATE_VERTEX,
	};

	static const SDL_GPUVertexAttribute kVertexAttributes[] =
	{
		{ .location = 0, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(GPUVertex, position) },
		{ .location = 1, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, .offset = offsetof(GPUVertex, normal) },
		{ .location = 2, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, .offset = offsetof(GPUVertex, uv) },
		{ .location = 3, .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, .offset = offsetof(GPUVertex, color) },
	};

	bool isBlended = key->blend == kBlend_Alpha || key->blend == kBlend_Additive;

	// Never write alpha. The window must remain opaque.
	SDL_GPUColorComponentFlags writeMask = 0;
	if (key->blend != kBlend_DepthOnly)
		writeMask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;

	SDL_GPUBlendFactor destinationFactor =
			key->blend == kBlend_Additive ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;

	SDL_GPUColorTargetDescription colorTarget =
	{
		.format = gColorFormat,
		.blend_state =
		{
			.enable_blend				= isBlended,
			.src_color_blendfactor		= SDL_GPU_BLENDFACTOR_SRC_ALPHA,
			.dst_color_blendfactor		= destinationFactor,
			.color_blend_op				= SDL_GPU_BLENDOP_ADD,
			.src_alpha_blendfactor		= SDL_GPU_BLENDFACTOR_SRC_ALPHA,
			.dst_alpha_blendfactor		= destinationFactor,
			.alpha_blend_op				= SDL_GPU_BLENDOP_ADD,
			.enable_color_write_mask	= true,
			.color_write_mask			= writeMask,
		},
	};

	SDL_GPUGraphicsPipelineCreateInfo info =
	{
		.vertex_shader		= gVertexShader,
		.fragment_shader	= gFragmentShaders[key->alphaTest],
		.vertex_input_state =
		{
			.vertex_buffer_descriptions	= &kVertexBuffer,
			.num_vertex_buffers			= 1,
			.vertex_attributes			= kVertexAttributes,
			.num_vertex_attributes		= SDL_arraysize(kVertexAttributes),
		},
		.primitive_type = key->lines ? SDL_GPU_PRIMITIVETYPE_LINELIST : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
		.rasterizer_state =
		{
			.fill_mode			= key->wireframe ? SDL_GPU_FILLMODE_LINE : SDL_GPU_FILLMODE_FILL,
			.cull_mode			= key->cull,
			.front_face			= SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE,
			.enable_depth_clip	= true,
		},
		.multisample_state =
		{
			.sample_count = gSampleCount,
		},
		.depth_stencil_state =
		{
			// LEQUAL for blended meshes: their depth info may already be in the z buffer
			.compare_op			= isBlended ? SDL_GPU_COMPAREOP_LESS_OR_EQUAL : SDL_GPU_COMPAREOP_LESS,
			.enable_depth_test	= true,
			.enable_depth_write	= key->depthWrite,
		},
		.target_info =
		{
			.color_target_descriptions	= &colorTarget,
			.num_color_targets			= 1,
			.depth_stencil_format		= gDepthFormat,
			.has_depth_stencil_target	= true,
		},
	};

	SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(gDevice, &info);
	GPU_ASSERT(pipeline, "SDL_CreateGPUGraphicsPipeline");
	return pipeline;
}

static SDL_GPUGraphicsPipeline* GetPipeline(const PipelineKey* key)
{
	int i = (int) key->blend;
	i = i * 3 + (int) key->cull;
	i = i * 2 + key->depthWrite;
	i = i * 2 + key->alphaTest;
	i = i * 2 + key->lines;
	i = i * 2 + key->wireframe;

	if (!gPipelines[i])
		gPipelines[i] = CreatePipeline(key);

	return gPipelines[i];
}


#pragma mark -

/****************************/
/*    SCENE STATE           */
/****************************/

void Render_InitState(const TQ3ColorRGBA* clearColor)
{
	gClearColor = (SDL_FColor) { clearColor->r, clearColor->g, clearColor->b, 1.0f };
	gSceneHasFog = false;

	RenderQueue_Init();
}

void Render_EnableFog(
		float camHither,
		float camYon,
		float fogHither,
		float fogYon,
		TQ3ColorRGBA fogColor)
{
	(void) camHither;

	gFog.color = fogColor;
	gFog.start = fogHither * camYon;
	gFog.end = fogYon * camYon;
	gSceneHasFog = true;
}

void Render_DisableFog(void)
{
	gSceneHasFog = false;
}

void Render_SetAmbientLight(const TQ3ColorRGB* color)
{
	gLights.ambient[0] = color->r;
	gLights.ambient[1] = color->g;
	gLights.ambient[2] = color->b;
}

void Render_SetFillLights(int numLights, const TQ3Vector3D* directions, const TQ3ColorRGB* colors)
{
	GAME_ASSERT(numLights >= 0 && numLights <= MAX_FILL_LIGHTS);

	gNumFillLights = numLights;

	SDL_zeroa(gLights.color);					// unused lights are black

	for (int i = 0; i < numLights; i++)
	{
		gFillLightDirections[i] = directions[i];
		gLights.color[i][0] = colors[i].r;
		gLights.color[i][1] = colors[i].g;
		gLights.color[i][2] = colors[i].b;
	}
}

// OpenGL's clip space goes from -W to W on the Z axis. SDL_GPU's goes from 0 to W.
static void SetProjection(const TQ3Matrix4x4* openGLProjection)
{
	gProjection = *openGLProjection;

	for (int row = 0; row < 4; row++)
		gProjection.value[row][2] = 0.5f * (gProjection.value[row][2] + gProjection.value[row][3]);
}

void Render_SetCameraMatrices(const TQ3Matrix4x4* viewToFrustum, const TQ3Matrix4x4* worldToView)
{
	GAME_ASSERT(!gIs2D);

	SetProjection(viewToFrustum);
	gWorldToEye = *worldToView;

	for (int i = 0; i < gNumFillLights; i++)
	{
		TQ3Vector3D d;
		Q3Vector3D_Transform(&gFillLightDirections[i], worldToView, &d);
		Q3Vector3D_Normalize(&d, &d);

		gLights.directionToLight[i][0] = -d.x;		// negate vector because the shader wants the direction towards the light
		gLights.directionToLight[i][1] = -d.y;
		gLights.directionToLight[i][2] = -d.z;
	}
}

void Render_SetViewport(int x, int y, int w, int h)
{
	gViewport = (SDL_GPUViewport)
	{
		.x			= x,
		.y			= gWindowHeight - (y + h),		// callers use OpenGL's convention: Y is the distance from the bottom
		.w			= w,
		.h			= h,
		.min_depth	= 0,
		.max_depth	= 1,
	};
}

void Render_ResetColor(void)
{
	// This only matters to OpenGL
}


#pragma mark -

/****************************/
/*    2D MODE               */
/****************************/

static void Enter2D(float left, float right, float bottom, float top)
{
	GAME_ASSERT(!gIs2D);

	gBackupProjection = gProjection;
	gBackupWorldToEye = gWorldToEye;
	gIs2D = true;

	// Same as glOrtho with near=0 and far=1000
	TQ3Matrix4x4 ortho = kIdentityMatrix;
	ortho.value[0][0] = 2.0f / (right - left);
	ortho.value[1][1] = 2.0f / (top - bottom);
	ortho.value[2][2] = -2.0f / 1000.0f;
	ortho.value[3][0] = -(right + left) / (right - left);
	ortho.value[3][1] = -(top + bottom) / (top - bottom);
	ortho.value[3][2] = -1.0f;

	SetProjection(&ortho);
	gWorldToEye = kIdentityMatrix;
}

void Render_Enter2D_Full640x480(void)
{
	if (gGamePrefs.force4x3AspectRatio)
	{
		TQ3Vector2D fitted = FitRectKeepAR(GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT, gWindowWidth, gWindowHeight);
		Render_SetViewport(
			(int) (0.5f * (gWindowWidth - fitted.x)),
			(int) (0.5f * (gWindowHeight - fitted.y)),
			(int) ceilf(fitted.x),
			(int) ceilf(fitted.y));
	}
	else
	{
		Render_SetViewport(0, 0, gWindowWidth, gWindowHeight);
	}

	Enter2D(0, 640, 480, 0);
}

void Render_Enter2D_NormalizedCoordinates(float aspect)
{
	Enter2D(-aspect, aspect, -1, 1);
}

void Render_Enter2D_NativeResolution(void)
{
	Enter2D(0, gWindowWidth, gWindowHeight, 0);
}

void Render_Exit2D(void)
{
	GAME_ASSERT(gIs2D);

	gProjection = gBackupProjection;
	gWorldToEye = gBackupWorldToEye;
	gIs2D = false;
}


#pragma mark -

/****************************/
/*    TEXTURES              */
/****************************/

static inline uint8_t Expand5To8(uint32_t c)
{
	c &= 31;
	return (uint8_t) ((c << 3) | (c >> 2));
}

// Converts pixels to RGBA8.
static void ConvertPixels(
		uint8_t* out,
		const void* pixels,
		RendererPixelFormat pixelFormat,
		int width,
		int height,
		int rowLengthInPixels,
		bool isOpaque)
{
	int bytesPerPixel = 0;
	switch (pixelFormat)
	{
		case kRendererPixelFormat_RGBA8:		bytesPerPixel = 4; break;
		case kRendererPixelFormat_BGR8:			bytesPerPixel = 3; break;
		case kRendererPixelFormat_ARGB8888:		bytesPerPixel = 4; break;
		case kRendererPixelFormat_ARGB1555:		bytesPerPixel = 2; break;
		default:
			DoFatalAlert("Unsupported renderer pixel format");
			return;
	}

	if (rowLengthInPixels <= 0)
		rowLengthInPixels = width;

	// Rows start on 4-byte boundaries, like in OpenGL
	size_t rowBytes = (((size_t) rowLengthInPixels * bytesPerPixel) + 3) & ~(size_t) 3;

	for (int y = 0; y < height; y++)
	{
		const uint8_t* in = (const uint8_t*) pixels + y * rowBytes;

		switch (pixelFormat)
		{
			case kRendererPixelFormat_RGBA8:
				SDL_memcpy(out, in, width * 4);
				if (isOpaque)
				{
					for (int x = 0; x < width; x++)
						out[4*x + 3] = 255;
				}
				break;

			case kRendererPixelFormat_BGR8:
				for (int x = 0; x < width; x++)
				{
					out[4*x + 0] = in[3*x + 2];
					out[4*x + 1] = in[3*x + 1];
					out[4*x + 2] = in[3*x + 0];
					out[4*x + 3] = 255;
				}
				break;

			case kRendererPixelFormat_ARGB8888:
				for (int x = 0; x < width; x++)
				{
					uint32_t p = ((const uint32_t*) in)[x];
					out[4*x + 0] = (uint8_t) (p >> 16);
					out[4*x + 1] = (uint8_t) (p >> 8);
					out[4*x + 2] = (uint8_t) p;
					out[4*x + 3] = isOpaque ? 255 : (uint8_t) (p >> 24);
				}
				break;

			case kRendererPixelFormat_ARGB1555:
				for (int x = 0; x < width; x++)
				{
					uint32_t p = ((const uint16_t*) in)[x];
					out[4*x + 0] = Expand5To8(p >> 10);
					out[4*x + 1] = Expand5To8(p >> 5);
					out[4*x + 2] = Expand5To8(p);
					out[4*x + 3] = (isOpaque || (p & 0x8000)) ? 255 : 0;
				}
				break;
		}

		out += width * 4;
	}
}

static bool IsTexture(RendererTextureName textureName)
{
	return textureName > 0
		&& (int) textureName <= gTextureSlots.count
		&& ((const GPUTextureSlot*) gTextureSlots.items)[textureName - 1].texture;
}

static GPUTextureSlot* GetTextureSlot(RendererTextureName textureName)
{
	GAME_ASSERT(textureName > 0 && (int) textureName <= gTextureSlots.count);

	GPUTextureSlot* slot = &((GPUTextureSlot*) gTextureSlots.items)[textureName - 1];
	GAME_ASSERT(slot->texture);

	return slot;
}

RendererTextureName Render_LoadTexture(
		RendererTextureFormat textureFormat,
		int width,
		int height,
		RendererPixelFormat pixelFormat,
		const void* pixels,
		RendererTextureFlags flags)
{
	GAME_ASSERT(gDevice);

	// Find a free slot
	GPUTextureSlot* slot = NULL;
	for (int i = 0; i < gTextureSlots.count && !slot; i++)
	{
		GPUTextureSlot* candidate = &((GPUTextureSlot*) gTextureSlots.items)[i];
		if (!candidate->texture)
			slot = candidate;
	}

	if (!slot)
		slot = (GPUTextureSlot*) AddItems(&gTextureSlots, 1);

	SDL_GPUTextureCreateInfo info =
	{
		.type					= SDL_GPU_TEXTURETYPE_2D,
		.format					= SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage					= SDL_GPU_TEXTUREUSAGE_SAMPLER,
		.width					= width,
		.height					= height,
		.layer_count_or_depth	= 1,
		.num_levels				= 1,
	};

	slot->texture = SDL_CreateGPUTexture(gDevice, &info);
	GPU_ASSERT(slot->texture, "SDL_CreateGPUTexture");

	slot->sampler = gSamplers
			[!gGamePrefs.lowDetail]
			[!!(flags & kRendererTextureFlags_ClampU)]
			[!!(flags & kRendererTextureFlags_ClampV)];

	slot->isOpaque = textureFormat == kRendererTextureFormat_RGB;

	RendererTextureName textureName = 1 + (RendererTextureName) (slot - (GPUTextureSlot*) gTextureSlots.items);

	Render_UpdateTexture(textureName, 0, 0, width, height, pixelFormat, pixels, 0);

	return textureName;
}

void Render_UpdateTexture(
		RendererTextureName textureName,
		int x,
		int y,
		int width,
		int height,
		RendererPixelFormat pixelFormat,
		const void* pixels,
		int rowLengthInPixels)
{
	const GPUTextureSlot* slot = GetTextureSlot(textureName);

	// Convert pixels straight into a transfer buffer
	SDL_GPUTransferBufferCreateInfo info =
	{
		.usage	= SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
		.size	= (uint32_t) width * height * 4,
	};
	SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(gDevice, &info);
	GPU_ASSERT(transfer, "SDL_CreateGPUTransferBuffer");

	uint8_t* mapped = (uint8_t*) SDL_MapGPUTransferBuffer(gDevice, transfer, false);
	GPU_ASSERT(mapped, "SDL_MapGPUTransferBuffer");
	ConvertPixels(mapped, pixels, pixelFormat, width, height, rowLengthInPixels, slot->isOpaque);
	SDL_UnmapGPUTransferBuffer(gDevice, transfer);

	// Queue the upload
	if (!gUploadCommandBuffer)
	{
		gUploadCommandBuffer = SDL_AcquireGPUCommandBuffer(gDevice);
		GPU_ASSERT(gUploadCommandBuffer, "SDL_AcquireGPUCommandBuffer");
		gUploadCopyPass = SDL_BeginGPUCopyPass(gUploadCommandBuffer);
	}

	SDL_UploadToGPUTexture(
			gUploadCopyPass,
			&(SDL_GPUTextureTransferInfo) { .transfer_buffer = transfer, .pixels_per_row = width, .rows_per_layer = height },
			&(SDL_GPUTextureRegion) { .texture = slot->texture, .x = x, .y = y, .w = width, .h = height, .d = 1 },
			false);

	SDL_ReleaseGPUTransferBuffer(gDevice, transfer);		// SDL holds on to it until the upload is done

	gPendingUploadBytes += info.size;
	if (gPendingUploadBytes >= MAX_PENDING_UPLOAD_BYTES)
		FlushTextureUploads();
}

void Render_DeleteTextures(int numTextures, const RendererTextureName* textureNames)
{
	if (!gDevice)
		return;

	for (int i = 0; i < numTextures; i++)
	{
		if (textureNames[i] == 0)
			continue;

		// The current frame may still need this texture, so don't release it right away
		GPUTextureSlot* slot = GetTextureSlot(textureNames[i]);
		*(SDL_GPUTexture**) AddItems(&gTexturesToRelease, 1) = slot->texture;
		SDL_zerop(slot);
	}

	if (!gFrameStarted)
		ReleaseDeletedTextures();
}


#pragma mark -

/****************************/
/*    DRAW COMMANDS         */
/****************************/

static GeometryLocation CopyGeometry(const TQ3TriMeshData* mesh, const TQ3Param2D* uvs)
{
	GeometryLocation location =
	{
		.firstIndex		= gIndices.count,
		.firstVertex	= gVertices.count,
		.isValid		= true,
	};

	GPUVertex* v = (GPUVertex*) AddItems(&gVertices, mesh->numPoints);

	for (int i = 0; i < mesh->numPoints; i++, v++)
	{
		v->position	= mesh->points[i];
		v->normal	= mesh->hasVertexNormals ? mesh->vertexNormals[i] : (TQ3Vector3D) {0,0,1};
		v->uv		= uvs ? uvs[i] : (TQ3Param2D) {0,0};
		v->color	= mesh->hasVertexColors ? mesh->vertexColors[i] : (TQ3ColorRGBA) {1,1,1,1};
	}

	SDL_COMPILE_TIME_ASSERT(TriangleSize, sizeof(mesh->triangles[0]) == 3 * sizeof(uint32_t));
	uint32_t* indices = (uint32_t*) AddItems(&gIndices, 3 * mesh->numTriangles);
	SDL_memcpy(indices, mesh->triangles, mesh->numTriangles * sizeof(mesh->triangles[0]));

	return location;
}

static void SetTransformUniforms(DrawUniforms* uniforms, const TQ3Matrix4x4* transform)
{
	TQ3Matrix4x4 objectToEye;

	if (transform)
		Q3Matrix4x4_Multiply(transform, &gWorldToEye, &objectToEye);
	else
		objectToEye = gWorldToEye;

	Q3Matrix4x4_Multiply(&objectToEye, &gProjection, &uniforms->objectToClip);

	for (int row = 0; row < 4; row++)
		uniforms->eyeZ[row] = objectToEye.value[row][2];

	// Normals need the inverse transpose of the 3x3 matrix. The cofactor matrix is the same thing times
	// the determinant. The shader normalizes the result, so we only need to fix the determinant's sign.
#define M(r,c) objectToEye.value[r][c]
	for (int r = 0; r < 3; r++)
	{
		int r1 = (r + 1) % 3;
		int r2 = (r + 2) % 3;
		for (int c = 0; c < 3; c++)
		{
			int c1 = (c + 1) % 3;
			int c2 = (c + 2) % 3;
			uniforms->normalToEye[r][c] = M(r1,c1) * M(r2,c2) - M(r1,c2) * M(r2,c1);
		}
		uniforms->normalToEye[r][3] = 0;
	}

	float determinant = 0;
	for (int c = 0; c < 3; c++)
		determinant += M(0,c) * uniforms->normalToEye[0][c];
#undef M

	if (determinant < 0)
	{
		for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			uniforms->normalToEye[r][c] = -uniforms->normalToEye[r][c];
	}
}

static bool IsMeshTextured(const TQ3TriMeshData* mesh)
{
	return gDebugMode != DEBUG_MODE_NOTEXTURES
			&& (mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask) != kQ3TexturingModeOff;
}

static void InitCommand(DrawCommand* command, const MeshQueueEntry* entry, BlendMode blend)
{
	const TQ3TriMeshData* mesh = entry->mesh;

	SDL_zerop(command);
	command->pipeline.blend	= blend;
	command->viewport		= gViewport;
	command->numIndices		= 3 * mesh->numTriangles;

	// Shards may outlive the texture of the object that they came from. Like OpenGL, draw those in plain white.
	if (IsMeshTextured(mesh) && IsTexture(mesh->glTextureName))
	{
		const GPUTextureSlot* slot = GetTextureSlot(mesh->glTextureName);
		command->texture = slot->texture;
		command->sampler = slot->sampler;
	}
	else
	{
		command->texture = gWhiteTexture;
		command->sampler = gSamplers[0][0][0];
	}

	SetTransformUniforms(&command->uniforms, entry->transform);
}

static void AddCommand(DrawCommand* command, const MeshQueueEntry* entry, GeometryLocation geometry)
{
	uint32_t statusBits = entry->mods->statusBits;
	bool keepBackfaces = statusBits & STATUS_BIT_KEEPBACKFACES;

	if (command->numIndices == 0)
		return;

	command->firstIndex		= geometry.firstIndex;
	command->firstVertex	= geometry.firstVertex;

#if RENDERER_DEBUG_DRAW
	command->pipeline.wireframe = gWireframe;
#endif

	// To keep backfaces on a transparent mesh, draw backfaces first, then frontfaces.
	// This enhances the appearance of e.g. translucent spheres,
	// without the need to depth-sort individual faces.
	if (statusBits & STATUS_BIT_KEEPBACKFACES_2PASS)
	{
		command->pipeline.cull = keepBackfaces ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_FRONT;
		*(DrawCommand*) AddItems(&gCommands, 1) = *command;
	}

	command->pipeline.cull = keepBackfaces ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
	*(DrawCommand*) AddItems(&gCommands, 1) = *command;
}

static GeometryLocation AddDepthCommand(const MeshQueueEntry* entry)
{
	const TQ3TriMeshData* mesh = entry->mesh;

	DrawCommand command;
	InitCommand(&command, entry, kBlend_DepthOnly);

	// Only the texture's alpha matters to the alpha test in this pass. If the mesh has vertex colors,
	// reset their alpha below. The color pass then needs its own copy of the geometry.
	command.uniforms.color = (TQ3ColorRGBA) {1,1,1,1};
	command.pipeline.depthWrite = true;
	command.pipeline.alphaTest = IsMeshTextured(mesh);

	GeometryLocation geometry = CopyGeometry(mesh, mesh->vertexUVs);

	if (mesh->hasVertexColors && command.pipeline.alphaTest)
	{
		GPUVertex* v = (GPUVertex*) gVertices.items + geometry.firstVertex;
		for (int i = 0; i < mesh->numPoints; i++)
			v[i].color.a = 1;
	}

	AddCommand(&command, entry, geometry);

	// Tell the color pass whether it can use the same geometry
	bool hasOwnUVs = entry->mods->statusBits & STATUS_BIT_REFLECTIONMAP;
	geometry.isValid = !hasOwnUVs && !(mesh->hasVertexColors && command.pipeline.alphaTest);
	return geometry;
}

static void AddShadingCommand(const MeshQueueEntry* entry, BlendMode blend, GeometryLocation geometry)
{
	const TQ3TriMeshData* mesh = entry->mesh;
	const RenderModifiers* mods = entry->mods;
	uint32_t statusBits = mods->statusBits;
	bool isOpaque = blend == kBlend_Opaque;

	DrawCommand command;
	InitCommand(&command, entry, blend);

	// Gouraud or null illumination
	bool isLit = !(statusBits & STATUS_BIT_NULLSHADER) && !(mesh->texturingMode & kQ3TexturingModeExt_NullShaderFlag);
	command.uniforms.isLit[0] = isLit ? 1 : 0;

	command.fog = gSceneHasFog && !(statusBits & STATUS_BIT_NOFOG);

	if (isOpaque)
	{
		command.pipeline.depthWrite = !(statusBits & STATUS_BIT_NOZWRITE);
		command.pipeline.alphaTest = (mesh->texturingMode & kQ3TexturingModeExt_OpacityModeMask) == kQ3TexturingModeAlphaTest;
	}

	// If the mesh has per-vertex colors, they override the mesh's diffuse color
	if (mesh->hasVertexColors)
	{
		command.uniforms.color = (TQ3ColorRGBA) { 1, 1, 1, isOpaque ? 1 : mods->autoFadeFactor };
	}
	else
	{
		command.uniforms.color = (TQ3ColorRGBA)
		{
			mesh->diffuseColor.r * mods->diffuseColor.r,
			mesh->diffuseColor.g * mods->diffuseColor.g,
			mesh->diffuseColor.b * mods->diffuseColor.b,
			isOpaque ? 1 : mesh->diffuseColor.a * mods->diffuseColor.a * mods->autoFadeFactor,
		};
	}

	if (!geometry.isValid)
	{
		const TQ3Param2D* uvs = mesh->vertexUVs;

		// Environment map effect
		if (statusBits & STATUS_BIT_REFLECTIONMAP)
		{
			EnvironmentMapTriMesh(mesh, entry->transform);
			uvs = gEnvMapUVs;
		}

		geometry = CopyGeometry(mesh, IsMeshTextured(mesh) ? uvs : NULL);
	}

	AddCommand(&command, entry, geometry);
}


#pragma mark -

/****************************/
/*    FRAME                 */
/****************************/

void Render_StartFrame(void)
{
	RenderQueue_StartFrame();

	gVertices.count = 0;
	gIndices.count = 0;
	gCommands.count = 0;
}

void Render_FlushQueue(void)
{
	GAME_ASSERT(gFrameStarted);

	// Nothing to draw?
	if (gMeshQueueSize == 0)
		return;

	RenderQueue_Sort();

	//--------------------------------------------------------------
	// PASS 1: OPAQUE COLOR + DEPTH
	// - Draw opaque meshes (pre-sorted front-to-back) to color AND depth buffers.
	// - Draw transparent meshes (pre-sorted back-to-front after opaque meshes) to depth buffer only.

	int numDeferredColorMeshes = 0;

	for (int i = 0; i < gMeshQueueSize; i++)
	{
		MeshQueueEntry* entry = gMeshQueuePtrs[i];

		if (!entry->meshIsTransparent)
		{
			// If the mesh is opaque, draw it now
			AddShadingCommand(entry, kBlend_Opaque, (GeometryLocation) { .isValid = false });
		}
		else
		{
			// If a transparent mesh wants to write to the Z-buffer, do it now
			GeometryLocation geometry = { .isValid = false };
			if (!(entry->mods->statusBits & STATUS_BIT_NOZWRITE))
				geometry = AddDepthCommand(entry);

			// Defer its color pass: shoot it back to start of queue for next pass
			gDeferredGeometry[numDeferredColorMeshes] = geometry;
			gMeshQueuePtrs[numDeferredColorMeshes] = entry;
			numDeferredColorMeshes++;
		}
	}

	//--------------------------------------------------------------
	// PASS 2: ALPHA-BLENDED COLOR
	// - Draw transparent meshes to color buffer only

	gRenderStats.meshesPass2 += numDeferredColorMeshes;

	for (int i = 0; i < numDeferredColorMeshes; i++)
	{
		const MeshQueueEntry* entry = gMeshQueuePtrs[i];
		bool isGlow = entry->mods->statusBits & STATUS_BIT_GLOW;
		AddShadingCommand(entry, isGlow ? kBlend_Additive : kBlend_Alpha, gDeferredGeometry[i]);
	}

	// Clear mesh draw queue
	gMeshQueueSize = 0;
}

static void UploadStreamBuffer(
		SDL_GPUCopyPass* copyPass,
		StreamBuffer* stream,
		SDL_GPUBufferUsageFlags usage,
		const GrowableArray* array)
{
	uint32_t size = (uint32_t) (array->count * array->itemSize);

	if (stream->capacity < size)
	{
		ReleaseStreamBuffer(stream);
		stream->capacity	= SDL_max(size + size / 2, 256 * 1024);
		stream->buffer		= SDL_CreateGPUBuffer(gDevice, &(SDL_GPUBufferCreateInfo) { .usage = usage, .size = stream->capacity });
		stream->transfer	= SDL_CreateGPUTransferBuffer(gDevice, &(SDL_GPUTransferBufferCreateInfo) { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = stream->capacity });
		GPU_ASSERT(stream->buffer && stream->transfer, "SDL_CreateGPUBuffer");
	}

	// Cycle the buffers, because the GPU may still be drawing the previous frame
	void* mapped = SDL_MapGPUTransferBuffer(gDevice, stream->transfer, true);
	GPU_ASSERT(mapped, "SDL_MapGPUTransferBuffer");
	SDL_memcpy(mapped, array->items, size);
	SDL_UnmapGPUTransferBuffer(gDevice, stream->transfer);

	SDL_UploadToGPUBuffer(
			copyPass,
			&(SDL_GPUTransferBufferLocation) { .transfer_buffer = stream->transfer },
			&(SDL_GPUBufferRegion) { .buffer = stream->buffer, .size = size },
			true);
}

static void DrawCommands(SDL_GPUCommandBuffer* commandBuffer, SDL_GPURenderPass* renderPass)
{
	const DrawCommand* commands = (const DrawCommand*) gCommands.items;

	SDL_BindGPUVertexBuffers(renderPass, 0, &(SDL_GPUBufferBinding) { .buffer = gVertexBuffer.buffer }, 1);
	SDL_BindGPUIndexBuffer(renderPass, &(SDL_GPUBufferBinding) { .buffer = gIndexBuffer.buffer }, SDL_GPU_INDEXELEMENTSIZE_32BIT);

	SDL_PushGPUVertexUniformData(commandBuffer, 1, &gLights, sizeof(gLights));

	const DrawCommand* previous = NULL;
	SDL_GPUGraphicsPipeline* previousPipeline = NULL;

	for (int i = 0; i < gCommands.count; i++)
	{
		const DrawCommand* command = &commands[i];

		SDL_GPUGraphicsPipeline* pipeline = GetPipeline(&command->pipeline);
		if (pipeline != previousPipeline)
			SDL_BindGPUGraphicsPipeline(renderPass, pipeline);

		if (!previous || SDL_memcmp(&previous->viewport, &command->viewport, sizeof(SDL_GPUViewport)))
			SDL_SetGPUViewport(renderPass, &command->viewport);

		if (!previous || previous->texture != command->texture || previous->sampler != command->sampler)
		{
			SDL_BindGPUFragmentSamplers(
					renderPass,
					0,
					&(SDL_GPUTextureSamplerBinding) { .texture = command->texture, .sampler = command->sampler },
					1);
		}

		if (!previous || previous->fog != command->fog)
		{
			gFog.enabled = command->fog ? 1 : 0;
			SDL_PushGPUFragmentUniformData(commandBuffer, 0, &gFog, sizeof(gFog));
		}

		SDL_PushGPUVertexUniformData(commandBuffer, 0, &command->uniforms, sizeof(command->uniforms));

		SDL_DrawGPUIndexedPrimitives(renderPass, command->numIndices, 1, command->firstIndex, (Sint32) command->firstVertex, 0);

		previous = command;
		previousPipeline = pipeline;
	}
}

void Render_EndFrame(void)
{
	GAME_ASSERT(gFrameStarted);

	Render_FlushQueue();

	gFrameStarted = false;

	FlushTextureUploads();

	SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(gDevice);
	GPU_ASSERT(commandBuffer, "SDL_AcquireGPUCommandBuffer");

	// This may block to keep pace with the display
	SDL_GPUTexture* windowTexture = NULL;
	uint32_t width = 0;
	uint32_t height = 0;
	bool didAcquire = SDL_WaitAndAcquireGPUSwapchainTexture(commandBuffer, gSDLWindow, &windowTexture, &width, &height);
	GPU_ASSERT(didAcquire, "SDL_WaitAndAcquireGPUSwapchainTexture");

	if (windowTexture)				// NULL if the window is hidden
	{
		if (gCommands.count > 0)
		{
			SDL_GPUCopyPass* copyPass = SDL_BeginGPUCopyPass(commandBuffer);
			UploadStreamBuffer(copyPass, &gVertexBuffer, SDL_GPU_BUFFERUSAGE_VERTEX, &gVertices);
			UploadStreamBuffer(copyPass, &gIndexBuffer, SDL_GPU_BUFFERUSAGE_INDEX, &gIndices);
			SDL_EndGPUCopyPass(copyPass);
		}

		ResizeRenderTargets(width, height);

		// Don't cycle our render targets. They're large, and cycling would keep several copies of each.

		SDL_GPUColorTargetInfo colorTarget =
		{
			.texture		= windowTexture,
			.clear_color	= gClearColor,
			.load_op		= SDL_GPU_LOADOP_CLEAR,
			.store_op		= SDL_GPU_STOREOP_STORE,
		};

		if (gMultisampleTarget)
		{
			colorTarget.texture			= gMultisampleTarget;
			colorTarget.resolve_texture	= windowTexture;
			colorTarget.store_op		= SDL_GPU_STOREOP_RESOLVE;
		}

		SDL_GPUDepthStencilTargetInfo depthTarget =
		{
			.texture			= gDepthTarget,
			.clear_depth		= 1,
			.load_op			= SDL_GPU_LOADOP_CLEAR,
			.store_op			= SDL_GPU_STOREOP_DONT_CARE,
			.stencil_load_op	= SDL_GPU_LOADOP_DONT_CARE,
			.stencil_store_op	= SDL_GPU_STOREOP_DONT_CARE,
		};

		SDL_GPURenderPass* renderPass = SDL_BeginGPURenderPass(commandBuffer, &colorTarget, 1, &depthTarget);
		if (gCommands.count > 0)
			DrawCommands(commandBuffer, renderPass);
		SDL_EndGPURenderPass(renderPass);
	}

	bool didSubmit = SDL_SubmitGPUCommandBuffer(commandBuffer);
	GPU_ASSERT(didSubmit, "SDL_SubmitGPUCommandBuffer");

	ReleaseDeletedTextures();
}


#if RENDERER_DEBUG_DRAW

#pragma mark -

/****************************/
/*    DEBUG DRAWING         */
/****************************/

void Render_DrawDebugLine(TQ3Point3D from, TQ3Point3D to)
{
	DrawCommand command;
	SDL_zero(command);

	command.pipeline.blend	= kBlend_Alpha;
	command.pipeline.lines	= true;
	command.pipeline.cull	= SDL_GPU_CULLMODE_NONE;
	command.texture			= gWhiteTexture;
	command.sampler			= gSamplers[0][0][0];
	command.viewport		= gViewport;
	command.uniforms.color	= (TQ3ColorRGBA) {1,1,1,1};
	command.firstIndex		= gIndices.count;
	command.numIndices		= 2;
	command.firstVertex		= gVertices.count;
	SetTransformUniforms(&command.uniforms, NULL);

	GPUVertex* vertices = (GPUVertex*) AddItems(&gVertices, 2);
	vertices[0] = (GPUVertex) { .position = from, .color = {1,1,1,1} };
	vertices[1] = (GPUVertex) { .position = to, .color = {1,1,1,1} };

	uint32_t* indices = (uint32_t*) AddItems(&gIndices, 2);
	indices[0] = 0;
	indices[1] = 1;

	*(DrawCommand*) AddItems(&gCommands, 1) = command;
}

void Render_SetWireframe(bool enable)
{
	gWireframe = enable;
}

#endif
