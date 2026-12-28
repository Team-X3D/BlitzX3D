#include "std.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

#include <objbase.h>

#include "bbblitz3d.h"
#include "bbgraphics.h"
#include "../blitz3d/blitz3d.h"
#include "../blitz3d/world.h"
#include "../blitz3d/texture.h"
#include "../blitz3d/cachedtexture.h"
#include "../blitz3d/brush.h"
#include "../blitz3d/camera.h"
#include "../blitz3d/sprite.h"
#include "../blitz3d/meshmodel.h"
#include "../blitz3d/loader_x.h"
#include "../blitz3d/loader_3ds.h"
#include "../blitz3d/loader_b3d.h"
#include "../blitz3d/loader_fbx.h"
#include "../blitz3d/md2model.h"
#include "../blitz3d/q3bspmodel.h"
#include "../blitz3d/meshutil.h"
#include "../blitz3d/pivot.h"
#include "../blitz3d/planemodel.h"
#include "../blitz3d/terrain.h"
#include "../blitz3d/listener.h"
#include "../blitz3d/cachedtexture.h"
#include "../MultiLang/MultiLang.h"
#include "../sdlruntime/sdleffect.h"
#include "../sdlruntime/sdlsound.h"
#include "../blitz3d/scene.h"

//Why is everything static?
sdlScene* sdl_scene;
extern sdlFileSystem* sdl_filesys;

static int tri_count;
static World* world;

World* bbGetWorld() {
	return world;
}

static std::unordered_set<Brush*> brush_set;
std::unordered_set<Texture*> texture_set;
struct EntityInfo {
	std::string name;
	bool alive;
	std::string filename;
};
static std::unordered_map<Entity*, EntityInfo> entity_map;

struct EntityCacheEntry {
	Entity* entity;
	bool alive;
};
static EntityCacheEntry entity_cache[256];

static inline EntityCacheEntry& entityCacheSlot(Entity* e) {
	return entity_cache[(reinterpret_cast<size_t>(e) >> 4) & 255];
}

static inline void cacheEntityAlive(Entity* e, bool alive) {
	EntityCacheEntry& c = entityCacheSlot(e);
	c.entity = e;
	c.alive = alive;
}

static inline bool entityIsAlive(Entity* e) {
	EntityCacheEntry& c = entityCacheSlot(e);
	if (c.entity == e) return c.alive;

	auto it = entity_map.find(e);
	bool alive = it != entity_map.end() && it->second.alive;
	c.entity = e;
	c.alive = alive;
	return alive;
}

static Listener* listener;

static bool stats_mode;

//converts 0...255 color to 0...1
static const float ctof = 1.0f / 255.0f;

static Vector projected, tformed;

static ObjCollision picked;

extern float stats3d[10];

static Loader_X loader_x;
static Loader_3DS loader_3ds;
static Loader_B3D loader_b3d;
static Loader_FBX loader_fbx;

static std::map<std::string, Transform> loader_mat_map;
static std::mutex loader_mat_mutex;

#define VALIDATE_ENTITY_VOID(e, func) \
if (!debugEntity(e, func)) return;

#define VALIDATE_ENTITY_RET(e, func, ret) \
    if (!debugEntity(e, func)) return ret;

static inline void debug3d(const char* function) {
	if (!sdl_scene) {
		ErrorLog(function, MultiLang::graphics_not_set);
	}
}

static inline void debugTexture(Texture* t, const char* function) {
	if (!texture_set.count(t)) {
		ErrorLog(function, MultiLang::texture_not_exist);
	}
}

static inline void debugBrush(Brush* b, const char* function) {
	if (!brush_set.count(b)) {
		ErrorLog(function, MultiLang::brush_not_exist);
	}
}

static void resolvePendingEntity(Entity* e);
static void resolveAllPending();
static void cancelPendingEntity(Entity* e);
static void cancelAllPending();

static inline bool debugEntity(Entity* e, const char* function) {
	resolvePendingEntity(e);
	if (entityIsAlive(e)) return true;

	auto it = entity_map.find(e);
	std::string name = "(unknown)";
	if (it != entity_map.end()) {
		name = it->second.name.empty() ? "(unnamed)" : it->second.name;
	}
	std::string msg = std::format("{}: Entity does not exist! (ptr : {}, name : {})", function, (void*)e, name);
	throw bbEx(msg.c_str());
	return false;
}

static inline void debugParent(Entity* e, const char* function) {
	debug3d(function);
	if (e) {
		resolvePendingEntity(e);
		if (!entityIsAlive(e)) {
			ErrorLog(function, MultiLang::parent_entity_not_exist);
		}
	}
}

static inline void debugMesh(MeshModel* m, const char* function) {
	debugEntity(m, function);
	if (!m->getMeshModel()) ErrorLog(function, MultiLang::entity_not_mesh);
}

static inline void debugObject(Object* o, const char* function) {
	debugEntity(o, function);
	if (!o->getObject()) ErrorLog(function, MultiLang::entity_not_object);
}

static inline void debugColl(Object* o, const char* function, int index) {
	debugObject(o, function);
	if (index<1 || index>o->getCollisions().size()) ErrorLog(function, MultiLang::collision_out_of_range);
}

static inline void debugCamera(Camera* c, const char* function) {
	debugEntity(c, function);
	if (!c->getCamera()) ErrorLog(function, MultiLang::entity_not_camera);
}

static inline void debugLight(Light* l, const char* function) {
	debugEntity(l, function);
	if (!l->getLight()) ErrorLog(function, MultiLang::entity_not_light);
}

static inline void debugModel(Model* m, const char* function) {
	debugEntity(m, function);
	if (!m->getModel()) ErrorLog(function, MultiLang::entity_not_model);
}

static inline void debugSprite(Sprite* s, const char* function) {
	debugModel(s, function);
	if (!s->getSprite()) ErrorLog(function, MultiLang::entity_not_sprite);
}

static inline void debugMD2(MD2Model* m, const char* function) {
	debugModel(m, function);
	if (!m->getMD2Model()) ErrorLog(function, MultiLang::entity_not_md2_model);
}

static inline void debugBSP(Q3BSPModel* m, const char* function) {
	debugModel(m, function);
	if (!m->getBSPModel()) ErrorLog(function, MultiLang::entity_not_bsp_model);
}

static inline void debugTerrain(Terrain* t, const char* function) {
	debugModel(t, function);
	if (!t->getTerrain()) ErrorLog(function, MultiLang::entity_not_terrain);
}

static inline void debugSegs(int n, const char* function) {
	debug3d(function);
	if (n < 3 || n>50) ErrorLog(function, MultiLang::illegal_number_segments);
}

static inline void debugVertex(Surface* s, const char* function, int n) {
	debug3d(function);
	if (n < 0 || n >= s->numVertices()) ErrorLog(function, MultiLang::vertex_out_of_range);
}

static inline void debugVertex(Surface* s, const char* function, int n, int t) {
	debug3d(function);
	if (n < 0 || n >= s->numVertices()) ErrorLog(function, MultiLang::vertex_out_of_range);
	if (t < 0 || t>1) ErrorLog(function, MultiLang::texture_coordinate_out_of_range);
}


static Entity* loadEntity(std::string t, int hint) {
	t = tolower(t);
	int n = t.rfind("."); if (n == std::string::npos) return 0;
	std::string ext = t.substr(n + 1);
	MeshLoader* l;

	if (ext == "x") l = &loader_x;
	else if (ext == "3ds") l = &loader_3ds;
	else if (ext == "b3d") l = &loader_b3d;
	else if (ext == "fbx") l = &loader_fbx;
	else return 0;

	Transform conv;
	{
		std::lock_guard<std::mutex> lock(loader_mat_mutex);
		auto it = loader_mat_map.find(ext);
		if (it != loader_mat_map.end()) conv = it->second;
	}

	CachedTexture::setPath(filenamepath(t));
	Entity* e = l->load(t, conv, hint);
	CachedTexture::setPath("");
	return e;
}

static bool isModelFile(const std::string& file) {
	std::string t = tolower(file);
	int n = t.rfind(".");
	if (n == std::string::npos) return false;
	std::string ext = t.substr(n + 1);
	return ext == "x" || ext == "3ds" || ext == "b3d";
}

struct AsyncModelJob {
	enum { STATE_QUEUED, STATE_LOADING, STATE_DONE, STATE_FAILED, STATE_CANCELLED };

	std::string file;
	int hint;
	std::atomic<int> state;
	std::mutex mutex;
	std::condition_variable cv;
	Entity* result = nullptr;

	AsyncModelJob(const std::string& f, int h) : file(f), hint(h), state(STATE_QUEUED) {}

	void wait() {
		std::unique_lock<std::mutex> lock(mutex);
		cv.wait(lock, [this]() {
			int s = state.load();
			return s == STATE_DONE || s == STATE_FAILED || s == STATE_CANCELLED;
		});
	}

	Entity* takeResult() {
		std::lock_guard<std::mutex> lock(mutex);
		Entity* e = result;
		result = nullptr;
		return e;
	}

	// called on main thread, worker deletes its result if it's still parsing
	void cancel() {
		Entity* e = nullptr;
		{
			std::lock_guard<std::mutex> lock(mutex);
			if (state.load() == STATE_DONE) {
				e = result;
				result = nullptr;
			}
			state.store(STATE_CANCELLED);
		}
		cv.notify_all();
		delete e;
	}
};

class AsyncModelLoader {
public:
	static AsyncModelLoader& instance() {
		static AsyncModelLoader loader;
		return loader;
	}

	std::shared_ptr<AsyncModelJob> load(const std::string& file, int hint) {
		auto job = std::make_shared<AsyncModelJob>(file, hint);
		{
			std::lock_guard<std::mutex> lock(mutex);
			queue.push_back(job);
		}
		cv.notify_one();
		return job;
	}

	void stop() {
		{
			std::lock_guard<std::mutex> lock(mutex);
			shutdown = true;
		}
		cv.notify_all();
		for (auto& t : threads) t.join();
		threads.clear();
	}

private:
	AsyncModelLoader() {
		unsigned count = std::thread::hardware_concurrency() / 2;
		if (count < 1) count = 1;
		if (count > 2) count = 2;
		for (unsigned n = 0; n < count; ++n) threads.emplace_back(&AsyncModelLoader::worker, this);
	}

	~AsyncModelLoader() {
		stop();
	}

	void worker() {
		HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

		for (;;) {
			std::shared_ptr<AsyncModelJob> job;
			{
				std::unique_lock<std::mutex> lock(mutex);
				cv.wait(lock, [this]() { return shutdown || !queue.empty(); });
				if (queue.empty()) break;
				job = queue.front();
				queue.pop_front();
			}

			{
				std::lock_guard<std::mutex> lock(job->mutex);
				if (job->state.load() == AsyncModelJob::STATE_CANCELLED) continue;
				job->state.store(AsyncModelJob::STATE_LOADING);
			}

			Entity::setDeferredLinking(true);
			Entity* e = nullptr;
			try {
				e = loadEntity(job->file, job->hint);
			}
			catch (...) {
				e = nullptr;
			}
			Entity::setDeferredLinking(false);

			{
				std::lock_guard<std::mutex> lock(job->mutex);
				if (job->state.load() == AsyncModelJob::STATE_CANCELLED) {
					delete e;
					e = nullptr;
				}
				else {
					job->result = e;
					job->state.store(e ? AsyncModelJob::STATE_DONE : AsyncModelJob::STATE_FAILED);
				}
			}
			job->cv.notify_all();
		}

		if (SUCCEEDED(co)) CoUninitialize();
	}

	std::deque<std::shared_ptr<AsyncModelJob>> queue;
	std::vector<std::thread> threads;
	std::mutex mutex;
	std::condition_variable cv;
	bool shutdown = false;
};

static void collapseMesh(MeshModel* mesh, Entity* e) {
	while (e->children()) {
		collapseMesh(mesh, e->children());
	}
	if (Model* p = e->getModel()) {
		if (MeshModel* t = p->getMeshModel()) {
			t->transform(e->getWorldTform());
			mesh->add(*t);
		}
	}
	delete e;
}

static void insert(Entity* e) {
	//if (debug) entity_set.insert(e);
	entity_map[e] = { "", true, "" };
	cacheEntityAlive(e, true);
	e->setVisible(true);
	e->setEnabled(true);
	e->getObject()->reset();
	for (Entity* p = e->children(); p; p = p->successor()) {
		insert(p);
	}
}

static Entity* insertEntity(Entity* e, Entity* p) {
	e->setParent(p);
	insert(e);
	return e;
}

static void nameEntityFromFile(Entity* e, const std::string& file) {
	if (!e || !e->getName().empty()) return;
	e->setName(filenamefile(file));
	auto it = entity_map.find(e);
	if (it != entity_map.end()) {
		it->second.name = e->getName();
		it->second.filename = file;
	}
}

struct PendingModel {
	std::shared_ptr<AsyncModelJob> job;
	Entity* entity;
	bool collapse;
	bool animate;
};

static std::unordered_map<Entity*, PendingModel> pending_models;

static void retargetAnimators(Entity* e, Object* from, Object* to) {
	if (Object* o = e->getObject()) {
		if (Animator* anim = o->getAnimator()) anim->retarget(from, to);
	}
	for (Entity* child = e->children(); child; child = child->successor()) {
		retargetAnimators(child, from, to);
	}
}

static void resolvePendingEntity(Entity* e) {
	auto it = pending_models.find(e);
	if (it == pending_models.end()) return;

	PendingModel pending = std::move(it->second);
	pending_models.erase(it);

	pending.job->wait();
	if (pending.job->state.load() == AsyncModelJob::STATE_DONE) {
		if (Entity* parsed = pending.job->takeResult()) {
			MeshModel* dst = static_cast<MeshModel*>(pending.entity);
			if (pending.collapse) {
				collapseMesh(dst, parsed);
			}
			else {
				MeshModel* src = static_cast<MeshModel*>(parsed);
				Transform local = src->getLocalTform();
				Animator* animator = src->getObject()->takeAnimator();

				dst->adopt(*src);
				dst->getObject()->adopt(*src->getObject());
				if (animator) {
					animator->retarget(src, dst);
					dst->setAnimator(animator);
				}

				while (Entity* child = src->children()) child->setParent(dst);
				dst->setLocalTform(local);
				for (Entity* child = dst->children(); child; child = child->successor()) {
					insert(child);
				}
				retargetAnimators(dst, src, dst);
				delete src;
			}

			if (pending.animate) {
				if (Animator* anim = dst->getObject()->getAnimator()) {
					anim->animate(1, 0, 0, 0);
				}
			}
		}
	}

	CachedTexture::flushAll();
}

static void resolveAllPending() {
	std::vector<Entity*> pending;
	pending.reserve(pending_models.size());
	for (auto& entry : pending_models) pending.push_back(entry.first);
	for (Entity* e : pending) resolvePendingEntity(e);
}

static void cancelPendingTree(Entity* e) {
	auto it = pending_models.find(e);
	if (it != pending_models.end()) {
		it->second.job->cancel();
		pending_models.erase(it);
	}
	for (Entity* child = e->children(); child; child = child->successor()) {
		cancelPendingTree(child);
	}
}

static void cancelPendingEntity(Entity* e) {
	cancelPendingTree(e);
}

static void cancelAllPending() {
	std::vector<PendingModel> pending;
	pending.reserve(pending_models.size());
	for (auto& entry : pending_models) pending.push_back(std::move(entry.second));
	pending_models.clear();
	for (auto& p : pending) p.job->cancel();
}

static void erase(Entity* e) {
	for (Entity* p = e->children(); p; p = p->successor()) {
		erase(p);
	}
	if (e->getListener()) listener = 0;
	auto it = entity_map.find(e);
	if (it != entity_map.end()) {
		it->second.alive = false;
	}
	cacheEntityAlive(e, false);
	//if (debug) entity_set.erase(e);
}

static Entity* findChild(Entity* e, const std::string& t) {
	if (e->getName() == t) return e;
	for (Entity* p = e->children(); p; p = p->successor()) {
		if (Entity* q = findChild(p, t)) return q;
	}
	return 0;
}

///////////////////////////
// GLOBAL WORLD COMMANDS //
///////////////////////////
void bbLoaderMatrix(BBStr* ext, float xx, float xy, float xz, float yx, float yy, float yz, float zx, float zy, float zz) {
	{
		std::lock_guard<std::mutex> lock(loader_mat_mutex);
		loader_mat_map.erase(*ext);
		loader_mat_map[*ext] = Transform(Matrix(Vector(xx, xy, xz), Vector(yx, yy, yz), Vector(zx, zy, zz)));
	}
	delete ext;
}

int bbHWTexUnits() {
	debug3d("HWTexUnits");
	return sdl_scene->hwTexUnits();
}

int bbGfxDriverCaps3D() {
	debug3d("GfxDriverCaps3D");
	return sdl_scene->gfxDriverCaps3D();
}

void bbHWMultiTex(int enable) {
	debug3d("HWMultiTex");
	sdl_scene->setHWMultiTex(!!enable);
}

void bbGpuSkinning(int enable) {
	debug3d("GpuSkinning");
	/*
	MeshModel::setGpuSkinningEnabled(!!enable);
	if (enable && sdl_graphics) sdl_graphics->ensureSkinningShader();
	*/
}

void bbMeshInstancing(int enable) {
	debug3d("MeshInstancing");
	Model::setInstancingEnabled(!!enable);
}

void bbWBuffer(int enable) {
	debug3d("WBuffer");
	sdl_scene->setWBuffer(!!enable);
}

void bbDither(int enable) {
	debug3d("Dither");
	sdl_scene->setDither(!!enable);
}

void bbAntiAlias(int enable) {
	debug3d("AntiAlias");
	if (sdl_runtime) sdl_runtime->setAntialiasRequest(!!enable);
	if (sdl_scene) sdl_scene->setAntialias(!!enable);
}

void bbWireFrame(int enable) {
	debug3d("WireFrame");
	sdl_scene->setWireframe(!!enable);
}

void bbAmbientLight(float r, float g, float b) {
	debug3d("AmbientLight");
	Vector t(r * ctof, g * ctof, b * ctof);
	sdl_scene->setAmbient(&(t.x));
}

void bbClearCollisions() {
	debug3d("ClearCollisions");
	world->clearCollisions();
}

void bbCollisions(int src_type, int dest_type, int method, int response) {
	debug3d("Collisions");
	world->addCollision(src_type, dest_type, method, response);
}

static int update_ms;

void bbUpdateWorld(float elapsed) {
	debug3d("UpdateWorld");
	resolveAllPending();
#ifdef BETA
	update_ms = sdl_runtime->getMilliSecs();
	world->update(elapsed);
	update_ms = sdl_runtime->getMilliSecs() - update_ms;
#else
	world->update(elapsed);
	return;
#endif
}

void bbCaptureWorld() {
	debug3d("CaptureWorld");
	resolveAllPending();
	world->capture();
}

void bbRenderWorld(float tween) {
	debug3d("RenderWorld");

	resolveAllPending();
	CachedTexture::flushAll();
	sdlSound::flushAll();

	//Should we remove this stuff?
#ifdef BETA
	int tris = sdl_scene->getTrianglesDrawn();
	int render_ms = sdl_runtime->getMilliSecs();
	world->render(tween);
	render_ms = sdl_runtime->getMilliSecs() - render_ms;

	extern int bbKeyHit(int);
	extern void bbDelay(int);
	bbDelay(0);
	if (bbKeyHit(0x57)) {
		stats_mode = !stats_mode;
	}
	if (bbKeyHit(0x58)) {
		//This stuff is broken.
		static int n;
		std::string t = "screenshot" + itoa(++n) + ".bmp";
		bbSaveBuffer(bbBackBuffer(), new BBStr(t));
	}

	if (!stats_mode) return;

	tris = sdl_scene->getTrianglesDrawn() - tris;

	static int time;
	int frame_ms = sdl_runtime->getMilliSecs() - time;
	time += frame_ms;

	int fps = frame_ms ? 1000 / frame_ms : 1000;
	int ups = update_ms ? 1000 / update_ms : 1000;
	int rps = render_ms ? 1000 / render_ms : 1000;

	std::string t_fps = "000" + itoa(fps); t_fps = t_fps.substr(t_fps.size() - 4);
	std::string t_ups = "000" + itoa(ups); t_ups = t_ups.substr(t_ups.size() - 4);
	std::string t_rps = "000" + itoa(rps); t_rps = t_rps.substr(t_rps.size() - 4);
	std::string t_tris = "00000" + itoa(tris); t_tris = t_tris.substr(t_tris.size() - 6);

	std::string t = "FPS:" + t_fps + " UPS:" + t_ups + " RPS:" + t_rps + " TRIS:" + t_tris;

	bbText(0, bbGraphicsHeight() - bbFontHeight(), new BBStr(t), 0, 0);
#else
	tri_count = sdl_scene->getTrianglesDrawn();
	world->render(tween);
	tri_count = sdl_scene->getTrianglesDrawn() - tri_count;
	return;
#endif
}

void bbRenderEntity(Entity* e, Camera* cam, float tween) {
	if (!sdl_scene) {
		ErrorLog("RenderEntity", MultiLang::graphics_not_set);
		return;
	}
	if (!e || !cam) {
		ErrorLog("RenderEntity", MultiLang::null_obj_ex);
		return;
	}
	if (!cam->getCamera()) {
		ErrorLog("RenderEntity", MultiLang::entity_not_camera);
		return;
	}

	resolvePendingEntity(e);
	extern World* world;
	if (world) {
		world->renderEntity(cam, e, tween);
	}
}

int bbTrisRendered() {
	return tri_count;
}

float bbStats3D(int n) {
	return stats3d[n];
}

int bbRunningUnderWine() {
	HMODULE ntdllModule = GetModuleHandleW(L"ntdll.dll");

	if (ntdllModule && GetProcAddress(ntdllModule, "wine_get_version")) return true;

	return false;
}

////////////////
// MEMORYINFO //
////////////////
int bbMemoryLoad() {
	return sdl_runtime->getMemoryLoad();
}

int bbTotalPhys() {
	return sdl_runtime->getTotalPhys();
}

int bbAvailPhys() {
	return sdl_runtime->getAvailPhys();
}

int bbTotalVirtual() {
	return sdl_runtime->getTotalVirtual();
}

int bbAvailVirtual() {
	return sdl_runtime->getAvailVirtual();
}

//////////////////////
// TEXTURE COMMANDS //
//////////////////////

//Note: modify canvas->backup() to NOT release backup image!
typedef BBStr* (*BBPathMutator)(BBStr*);
static BBPathMutator pathMutator = nullptr;

static std::string applyPathMutator(const std::string& path) {
	if (!pathMutator) return path;
	BBStr* r = pathMutator(new BBStr(path));
	std::string out = r ? *r : path;
	delete r;
	return out;
}

#ifdef USING_LAME_FEATURES
void bbSetTextureLoadPathMutator(void* handler) {
	pathMutator = reinterpret_cast<BBPathMutator>(handler);
	CachedTexture::setPathMutator(pathMutator ? applyPathMutator : nullptr);
}
#endif

Texture* bbLoadTexture(BBStr* file, int flags) {
	debug3d("LoadTexture");
	std::string path = applyPathMutator(*file);
	delete file;
	Texture* t = new Texture(path, flags);
	if (!t->valid()) { delete t; return 0; }
	texture_set.insert(t);
	return t;
}

Texture* bbLoadAnimTexture(BBStr* file, int flags, int w, int h, int first, int cnt) {
	debug3d("LoadAnimTexture");
	Texture* t = new Texture(applyPathMutator(*file), flags, w, h, first, cnt);
	delete file;
	if (!t->valid()) {
		delete t;
		return 0;
	}
	texture_set.insert(t);
	return t;
}

Texture* bbCreateTexture(int w, int h, int flags, int frames) {
	debug3d("CreateTexture");
	if (frames <= 0) {
		ErrorLog("CreateTexture", MultiLang::illegal_texture_frames);
	}
	Texture* t = new Texture(w, h, flags, frames);
	texture_set.insert(t);
	return t;
}

void bbFreeTexture(Texture* t) {
	if (!t) return;
	debugTexture(t, "FreeTexture");
	if (texture_set.erase(t)) delete t;
}

#ifdef USING_LAME_FEATURES
int bbGetTexturesCount() {
	return (int)texture_set.size();
}

Texture* bbGetTexture(int id) {
	if (id < 0) return 0;
	for (Texture* t : texture_set) {
		if (id-- == 0) return t;
	}
	return 0;
}
#endif

void bbTextureBlend(Texture* t, int blend) {
	debugTexture(t, "TextureBlend");
	t->setBlend(blend);
}

void bbTextureCoords(Texture* t, int flags) {
	debugTexture(t, "TextureCoords");
	t->setFlags(flags);
}

void bbTextureBumpEnvMat(Texture* t, int x, int y, float envmat) {
	debugTexture(t, "TextureBumpEnvMat");
	t->setBumpEnvMat(x, y, envmat);
}

void bbTextureBumpEnvScale(Texture* t, float envscale) {
	debugTexture(t, "TextureBumpEnvScale");
	t->setBumpEnvScale(envscale);
}

void bbTextureBumpEnvOffset(Texture* t, float envoffset) {
	debugTexture(t, "TextureBumpEnvOffset");
	t->setBumpEnvOffset(envoffset);
}

void bbScaleTexture(Texture* t, float u_scale, float v_scale) {
	debugTexture(t, "ScaleTexture");
	t->setScale(1 / u_scale, 1 / v_scale);
}

void bbRotateTexture(Texture* t, float angle) {
	debugTexture(t, "RotateTexture");
	t->setRotation(-angle * dtor);
}

void bbPositionTexture(Texture* t, float u_pos, float v_pos) {
	debugTexture(t, "PositionTexture");
	t->setPosition(-u_pos, -v_pos);
}

void bbTextureLodBias(float bias) {
	sdl_scene->textureLodBias = *((DWORD*)&bias);
}

void bbTextureAnisotropic(int level) {
	sdl_scene->textureAnisotropic = level;
}

void bbBumpNormalize(int enable) {
	if (sdl_scene) sdl_scene->setBumpNormalize(enable != 0);
}

int bbTextureWidth(Texture* t) {
	debugTexture(t, "TextureWidth");
	sdlCanvas* c = t->getCanvas(0);
	return c ? c->getWidth() : 0;
}

int bbTextureHeight(Texture* t) {
	debugTexture(t, "TextureHeight");
	sdlCanvas* c = t->getCanvas(0);
	return c ? c->getHeight() : 0;
}

BBStr* bbTextureName(Texture* t) {
	debugTexture(t, "TextureName");
	CachedTexture* c = t->getCachedTexture();
	return c ? new BBStr(c->getName().c_str()) : new BBStr("");
}

void bbSetCubeFace(Texture* t, int face) {
	debugTexture(t, "SetCubeFace");
	if (sdlCanvas* c = t->getCanvas(0)) {
		c->setCubeFace(face);
	}
}

void bbSetCubeMode(Texture* t, int mode) {
	debugTexture(t, "SetCubeMode");
	if (sdlCanvas* c = t->getCanvas(0)) {
		c->setCubeMode(mode);
	}
}

sdlCanvas* bbTextureBuffer(Texture* t, int frame) {
	//v1.04
	debugTexture(t, "TextureBuffer");
	if (!t || !texture_set.count(t)) return 0;
	if (sdlCanvas* c = t->getCanvas(frame)) {
		if (c->getDepth()) return c;
	}
	return 0;
}

void  bbClearTextureFilters() {
	debug3d("ClearTextureFilters");
	Texture::clearFilters();
}

void  bbTextureFilter(BBStr* t, int flags) {
	debug3d("TextureFilter");
	Texture::addFilter(*t, flags);
	delete t;
}

////////////////////
// BRUSH COMMANDS //
////////////////////
Brush* bbCreateBrush(float r, float g, float b) {
	debug3d("CreateBrush");
	Brush* br = new Brush();
	br->setColor(Vector(r * ctof, g * ctof, b * ctof));
	brush_set.insert(br);
	return br;
}

Brush* bbLoadBrush(BBStr* file, int flags, float u_scale, float v_scale) {
	debug3d("LoadBrush");
	Texture t(applyPathMutator(*file), flags);
	delete file; if (!t.getCanvas(0)) return 0;
	if (u_scale != 1 || v_scale != 1) t.setScale(1 / u_scale, 1 / v_scale);
	Brush* br = bbCreateBrush(255, 255, 255);
	br->setTexture(0, t, 0);
	return br;
}

void  bbFreeBrush(Brush* b) {
	if (!b) return;
	debugBrush(b, "FreeBrush");
	if (brush_set.erase(b)) delete b;
}

#ifdef USING_LAME_FEATURES
int bbGetBrushesCount() {
	return (int)brush_set.size();
}

Brush* bbGetBrush(int id) {
	if (id < 0) return 0;
	for (Brush* b : brush_set) {
		if (id-- == 0) return b;
	}
	return 0;
}
#endif

void  bbBrushColor(Brush* br, float r, float g, float b) {
	debugBrush(br, "BrushColor");
	br->setColor(Vector(r * ctof, g * ctof, b * ctof));
}

void  bbBrushAlpha(Brush* b, float alpha) {
	debugBrush(b, "BrushAlpha");
	b->setAlpha(alpha);
}

void  bbBrushShininess(Brush* b, float n) {
	debugBrush(b, "BrushShininess");
	b->setShininess(n);
}

#ifdef USING_LAME_FEATURES
void bbBrushMaterial(Brush* b, float roughness, float metallic) {
	debugBrush(b, "BrushMaterial");
	b->setMaterial(roughness, metallic);
}
#endif

void  bbBrushTexture(Brush* b, Texture* t, int frame, int index) {
	debugBrush(b, "BrushTexture");
	debugTexture(t, "BrushTexture");
	b->setTexture(index, *t, frame);
}

Texture* bbGetBrushTexture(Brush* b, int index) {
	debugBrush(b, "GetBrushTexture");
	Texture* tex = new Texture(b->getTexture(index));
	texture_set.insert(tex);
	return tex;
}

#ifdef USING_LAME_FEATURES
Texture* bbGetEntityTexture(Model* m, int index) {
	debugModel(m, "GetEntityTexture");
	Texture* tex = new Texture(m->getBrush().getTexture(index));
	texture_set.insert(tex);
	return tex;
}

sdlCanvas* bbGetEntityTextureBuffer(Model* m, int tid, int bid) {
	return bbTextureBuffer(bbGetEntityTexture(m, tid), bid);
}
#endif

void  bbBrushBlend(Brush* b, int blend) {
	debugBrush(b, "BrushBlend");
	b->setBlend(blend);
}

#ifdef USING_LAME_FEATURES
int bbGetBrushBlend(Brush* b) {
	debugBrush(b, "GetBrushBlend");
	return b->getBlend();
}
#endif

void  bbBrushFX(Brush* b, int fx) {
	debugBrush(b, "BrushFX");
	b->setFX(fx);
}

///////////////////
// MESH COMMANDS //
///////////////////
Entity* bbCreateMesh(Entity* p) {
	debugParent(p, "CreateMesh");
	MeshModel* m = new MeshModel();
	return insertEntity(m, p);
}

static bool modelFileExists(const std::string& file) {
	if (!isModelFile(file)) return false;
	DWORD attrs = GetFileAttributesA(file.c_str());
	return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

Entity* bbLoadMesh(BBStr* f, Entity* p) {
	debugParent(p, "LoadMesh");
	std::string file = *f;
	delete f;

	if (!modelFileExists(file)) return 0;

	MeshModel* m = new MeshModel();
	Entity* r = insertEntity(m, p);
	nameEntityFromFile(r, file);
	pending_models[r] = { AsyncModelLoader::instance().load(file, MeshLoader::HINT_COLLAPSE), r, true, false };
	CachedTexture::flushAll();
	return r;
}

Entity* bbLoadAnimMesh(BBStr* f, Entity* p) {
	debugParent(p, "LoadAnimMesh");
	std::string file = *f;
	delete f;

	if (!modelFileExists(file)) return 0;

	MeshModel* m = new MeshModel();
	Entity* r = insertEntity(m, p);
	nameEntityFromFile(r, file);
	pending_models[r] = { AsyncModelLoader::instance().load(file, 0), r, false, true };
	CachedTexture::flushAll();
	return r;
}

Entity* bbCreateCube(Entity* p) {
	debugParent(p, "CreateCube");
	Entity* e = MeshUtil::createCube(Brush());
	return insertEntity(e, p);
}

Entity* bbCreateSphere(int segs, Entity* p) {
	debugParent(p, "CreateSphere");
	if (segs < 2 || segs > 100) ErrorLog("CreateSphere", MultiLang::illegal_number_segments);
	Entity* e = MeshUtil::createSphere(Brush(), segs);
	return insertEntity(e, p);
}

Entity* bbCreateCylinder(int segs, int solid, Entity* p) {
	debugParent(p, "CreateCylinder");
	if (segs < 3 || segs > 100) ErrorLog("CreateCylinder", MultiLang::illegal_number_segments);
	Entity* e = MeshUtil::createCylinder(Brush(), segs, !!solid);
	return insertEntity(e, p);
}

Entity* bbCreateCone(int segs, int solid, Entity* p) {
	debugParent(p, "CreateCone");
	if (segs < 3 || segs > 100) ErrorLog("CreateCone", MultiLang::illegal_number_segments);
	Entity* e = MeshUtil::createCone(Brush(), segs, !!solid);
	return insertEntity(e, p);
}

Entity* bbCopyMesh(MeshModel* m, Entity* p) {
	debugMesh(m, "CopyMesh");
	debugParent(p, "CopyMesh");

	MeshModel* t = new MeshModel();
	t->add(*m);
	return insertEntity(t, p);
}

void  bbScaleMesh(MeshModel* m, float x, float y, float z) {
	debugMesh(m, "ScaleMesh");
	m->transform(scaleMatrix(x, y, z));
}

void  bbRotateMesh(MeshModel* m, float x, float y, float z) {
	debugMesh(m, "RotateMesh");
	m->transform(rotationMatrix(x * dtor, y * dtor, z * dtor));
}

void  bbPositionMesh(MeshModel* m, float x, float y, float z) {
	debugMesh(m, "PositionMesh");
	m->transform(Vector(x, y, z));
}

void  bbFitMesh(MeshModel* m, float x, float y, float z, float w, float h, float d, int uniform) {
	debugMesh(m, "FitMesh");
	Box box(Vector(x, y, z));
	box.update(Vector(x + w, y + h, z + d));
	const Box& curr_box = m->getBox();
	float x_scale = box.width() / curr_box.width();
	float y_scale = box.height() / curr_box.height();
	float z_scale = box.depth() / curr_box.depth();
	Transform t;
	if (uniform) {
		if (x_scale < y_scale && x_scale < z_scale) {
			y_scale = z_scale = x_scale;
		}
		else if (y_scale < x_scale && y_scale < z_scale) {
			x_scale = z_scale = y_scale;
		}
		else {
			x_scale = y_scale = z_scale;
		}
	}
	t.m.i.x = x_scale;
	t.m.j.y = y_scale;
	t.m.k.z = z_scale;
	t.v = box.centre() - t.m * curr_box.centre();
	m->transform(t);
}

void  bbFlipMesh(MeshModel* m) {
	debugMesh(m, "FlipMesh");
	m->flipTriangles();
}

void  bbPaintMesh(MeshModel* m, Brush* b) {
	debugMesh(m, "PaintMesh");
	debugBrush(b, "PaintMesh");
	m->paint(*b);
}

void  bbAddMesh(MeshModel* src, MeshModel* dest) {
	debugMesh(src, "AddMesh");
	debugMesh(dest, "AddMesh");
	if (src == dest) ErrorLog("AddMesh", MultiLang::mesh_cannot_add_to_self);

	dest->add(*src);
}

void  bbUpdateNormals(MeshModel* m) {
	debugMesh(m, "UpdateNormals");
	m->updateNormals();
}

void  bbLightMesh(MeshModel* m, float r, float g, float b, float range, float x, float y, float z) {
	debugMesh(m, "LightMesh");
	MeshUtil::lightMesh(m, Vector(x, y, z), Vector(r * ctof, g * ctof, b * ctof), range);
}

float  bbMeshWidth(MeshModel* m) {
	debugMesh(m, "MeshWidth");
	return m->getBox().width();
}

float  bbMeshHeight(MeshModel* m) {
	debugMesh(m, "MeshHeight");
	return m->getBox().height();
}

float  bbMeshDepth(MeshModel* m) {
	debugMesh(m, "MeshDepth");
	return m->getBox().depth();
}

int  bbMeshesIntersect(MeshModel* a, MeshModel* b) {
	debugMesh(a, "MeshesIntersect");
	debugMesh(b, "MeshesIntersect");
	return a->intersects(*b);
}

int  bbCountSurfaces(MeshModel* m) {
	debugMesh(m, "CountSurfaces");
	return m->getSurfaces().size();
}

Surface* bbGetSurface(MeshModel* m, int index) {
	debugMesh(m, "GetSurface");
	if (index < 1 || index > m->getSurfaces().size()) {
		ErrorLog("GetSurface", MultiLang::surface_out_of_range);
	}
	return m->getSurfaces()[index - 1];
}

void bbMeshCullBox(MeshModel* m, float x, float y, float z, float width, float height, float depth) {
	debugMesh(m, "MeshCullBox");
	m->setCullBox(Box(Vector(x, y, z), Vector(x + width, y + height, z + depth)));
}

#ifdef USING_LAME_FEATURES
void bbGetMeshBox(MeshModel* m, float* x, float* y, float* z, float* width, float* height, float* depth) {
	debugMesh(m, "GetMeshBox");
	Box box = m->getWorldBounds();
	if (x) *x = box.a.x;
	if (y) *y = box.a.y;
	if (z) *z = box.a.z;
	if (width) *width = box.b.x - box.a.x;
	if (height) *height = box.b.y - box.a.y;
	if (depth) *depth = box.b.z - box.a.z;
}
#endif

//EFFECTS

sdlEffect* bbLoadEffect(BBStr* filename) {
	debug3d("LoadEffect");
	std::string f = *filename;
	delete filename;
	sdlEffect* e = sdl_graphics->createEffect(f);
	if (!e) return nullptr;
	return e;
}

void bbFreeEffect(sdlEffect* effect) {
	if (!effect) return;
	if (sdl_graphics->verifyEffect(effect))
		sdl_graphics->freeEffect(effect);
}

void bbSetEntityEffect(Entity* e, sdlEffect* effect) {
	debugEntity(e, "SetEntityEffect");
	if (Model* m = e->getModel()) {
		m->setEffect(effect);
	}
	else {
		ErrorLog("SetEntityEffect", MultiLang::entity_not_model);
	}
}

void bbSetBrushEffect(Brush* b, sdlEffect* effect) {
	debugBrush(b, "SetBrushEffect");
	b->setEffect(effect);
}

void bbSetEffectFloat(sdlEffect* effect, BBStr* name, float value) {
	if (!effect || !name) return;
	if (!sdl_graphics->verifyEffect(effect)) { delete name; return; }
	effect->setFloat(*name, value);
	delete name;
}

void bbEffectBool(sdlEffect* effect, BBStr* name, int value) {
	bbSetEffectFloat(effect, name, value ? 1.0f : 0.0f);
}

void bbEffectInt(sdlEffect* effect, BBStr* name, int value) {
	bbSetEffectFloat(effect, name, (float)value);
}

void bbSetEffectVector(sdlEffect* effect, BBStr* name, float x, float y, float z, float w) {
	if (!effect || !name) return;
	if (!sdl_graphics->verifyEffect(effect)) { delete name; return; }
	float vec[4] = { x, y, z, w };
	effect->setVector(*name, vec);
	delete name;
}

void bbSetEffectMatrix(sdlEffect* effect, BBStr* name,
	float m11, float m12, float m13, float m14,
	float m21, float m22, float m23, float m24,
	float m31, float m32, float m33, float m34,
	float m41, float m42, float m43, float m44) {
	if (!effect || !name) return;
	if (!sdl_graphics->verifyEffect(effect)) { delete name; return; }
	D3DXMATRIX mat = {
		m11, m12, m13, m14,
		m21, m22, m23, m24,
		m31, m32, m33, m34,
		m41, m42, m43, m44
	};
	effect->setMatrix(*name, mat);
	delete name;
}

void bbSetEffectTexture(sdlEffect* effect, BBStr* name, Texture* tex) {
	if (!effect || !tex) return;
	if (!sdl_graphics->verifyEffect(effect)) { delete name; return; }
	sdlCanvas* c = tex->getCanvas(0);
	if (c) {
		effect->setTextureCanvas(*name, c);
	}
	delete name;
}

//////////////////////
// SURFACE COMMANDS //
//////////////////////
Surface* bbFindSurface(MeshModel* m, Brush* b) {
	debugMesh(m, "FindSurface");
	debugBrush(b, "FindSurface");
	return m->findSurface(*b);
}

Surface* bbCreateSurface(MeshModel* m, Brush* b) {
	debugMesh(m, "CreateSurface");
	if (b) debugBrush(b, "CreateSurface");
	Surface* s = b ? m->createSurface(*b) : m->createSurface(Brush());
	return s;
}

Brush* bbGetSurfaceBrush(Surface* s) {
	Brush* br = new Brush(s->getBrush());
	brush_set.insert(br);
	return br;
}

Brush* bbGetEntityBrush(Model* m) {
	debugModel(m, "GetEntityBrush");
	Brush* br = new Brush(m->getBrush());
	brush_set.insert(br);
	return br;
}

void  bbClearSurface(Surface* s, int verts, int tris) {
	s->clear(!!verts, !!tris);
}

void  bbPaintSurface(Surface* s, Brush* b) {
	debugBrush(b, "PaintSurface");
	s->setBrush(*b);
}

int  bbAddVertex(Surface* s, float x, float y, float z, float tu, float tv, float tw) {
	Surface::Vertex v;
	v.coords = Vector(x, y, z);
	v.color = 0xffffffff;
	v.tex_coords[0][0] = v.tex_coords[1][0] = tu;
	v.tex_coords[0][1] = v.tex_coords[1][1] = tv;
	s->addVertex(v);
	return s->numVertices() - 1;
}

int  bbAddTriangle(Surface* s, int v0, int v1, int v2) {
	Surface::Triangle t;
	t.verts[0] = v0; t.verts[1] = v1; t.verts[2] = v2;
	s->addTriangle(t);
	return s->numTriangles() - 1;
}

static Vector particle_axis_x(1, 0, 0);
static Vector particle_axis_y(0, 1, 0);

void  bbParticleBasis(float xx, float xy, float xz, float yx, float yy, float yz) {
	particle_axis_x = Vector(xx, xy, xz);
	particle_axis_y = Vector(yx, yy, yz);
}

void  bbAddParticle(Surface* s, float x, float y, float z, float sx, float sy, float angle, float r, float g, float b, float a) {
	if (r < 0)r = 0; else if (r > 255)r = 255;
	if (g < 0)g = 0; else if (g > 255)g = 255;
	if (b < 0)b = 0; else if (b > 255)b = 255;
	a *= 255; if (a < 0)a = 0; else if (a > 255)a = 255;
	unsigned argb = (int(a) << 24) | (int(r) << 16) | (int(g) << 8) | int(b);

	float rad = angle * (float)dtor;
	float c = cosf(rad), sn = sinf(rad);
	Vector ex = (particle_axis_x * c + particle_axis_y * sn) * sx;
	Vector ey = (particle_axis_y * c - particle_axis_x * sn) * sy;
	Vector ctr(x, y, z);

	Vector pts[4] = {
		ctr + ex - ey,
		ctr - ex - ey,
		ctr + ex + ey,
		ctr - ex + ey
	};
	static const float uvs[4][2] = { { 0,0 }, { 1,0 }, { 0,1 }, { 1,1 } };

	int base = s->numVertices();
	for (int k = 0; k < 4; ++k) {
		Surface::Vertex v;
		v.coords = pts[k];
		v.normal = Vector(0, 0, 0);
		v.color = argb;
		v.tex_coords[0][0] = v.tex_coords[1][0] = uvs[k][0];
		v.tex_coords[0][1] = v.tex_coords[1][1] = uvs[k][1];
		s->addVertex(v);
	}
	Surface::Triangle t0, t1;
	t0.verts[0] = base; t0.verts[1] = base + 1; t0.verts[2] = base + 2;
	t1.verts[0] = base + 2; t1.verts[1] = base + 1; t1.verts[2] = base + 3;
	s->addTriangle(t0);
	s->addTriangle(t1);
}

void  bbVertexCoords(Surface* s, int n, float x, float y, float z) {
	s->setCoords(n, Vector(x, y, z));
}

void  bbVertexNormal(Surface* s, int n, float x, float y, float z) {
	s->setNormal(n, Vector(x, y, z));
}

void  bbVertexColor(Surface* s, int n, float r, float g, float b, float a) {
	if (r < 0)r = 0; else if (r > 255)r = 255;
	if (g < 0)g = 0; else if (g > 255)g = 255;
	if (b < 0)b = 0; else if (b > 255)b = 255;
	a *= 255; if (a < 0)a = 0; else if (a > 255)a = 255;
	s->setColor(n, (int(a) << 24) | (int(r) << 16) | (int(g) << 8) | int(b));
}

void  bbVertexTexCoords(Surface* s, int n, float u, float v, float w, int set) {
	s->setTexCoords(n, Vector(u, v, w), set);
}

int  bbCountVertices(Surface* s) {
	return s->numVertices();
}

int  bbCountTriangles(Surface* s) {
	return s->numTriangles();
}

float  bbVertexX(Surface* s, int n) {
	debugVertex(s, "VertexX", n);
	return s->getVertex(n).coords.x;
}

float  bbVertexY(Surface* s, int n) {
	debugVertex(s, "VertexY", n);
	return s->getVertex(n).coords.y;
}

float  bbVertexZ(Surface* s, int n) {
	debugVertex(s, "VertexZ", n);
	return s->getVertex(n).coords.z;
}

float  bbVertexNX(Surface* s, int n) {
	debugVertex(s, "VertexNX", n);
	return s->getVertex(n).normal.x;
}

float  bbVertexNY(Surface* s, int n) {
	debugVertex(s, "VertexNY", n);
	return s->getVertex(n).normal.y;
}

float  bbVertexNZ(Surface* s, int n) {
	debugVertex(s, "VertexNZ", n);
	return s->getVertex(n).normal.z;
}

float  bbVertexRed(Surface* s, int n) {
	debugVertex(s, "VertexRed", n);
	return (s->getVertex(n).color & 0xff0000) >> 16;
}

float  bbVertexGreen(Surface* s, int n) {
	debugVertex(s, "VertexGreen", n);
	return (s->getVertex(n).color & 0xff00) >> 8;
}

float  bbVertexBlue(Surface* s, int n) {
	debugVertex(s, "VertexBlue", n);
	return s->getVertex(n).color & 0xff;
}
float  bbVertexAlpha(Surface* s, int n) {
	debugVertex(s, "VertexAlpha", n);
	return ((s->getVertex(n).color & 0xff000000) >> 24) / 255.0f;
}
float  bbVertexU(Surface* s, int n, int t) {
	debugVertex(s, "VertexU", n, t);
	return s->getVertex(n).tex_coords[t][0];
}
float  bbVertexV(Surface* s, int n, int t) {
	debugVertex(s, "VertexV", n, t);
	return s->getVertex(n).tex_coords[t][1];
}
float  bbVertexW(Surface* s, int n, int t) {
	debugVertex(s, "VertexW", n, t);
	return 1;
}
int  bbTriangleVertex(Surface* s, int n, int v) {
	return s->getTriangle(n).verts[v];
}

/////////////////////
// CAMERA COMMANDS //
/////////////////////
Entity* bbCreateCamera(Entity* p) {
	debugParent(p, "CreateCamera");
	int x, y, w, h;
	sdl_canvas->getViewport(&x, &y, &w, &h);
	Camera* c = new Camera();
	c->setViewport(x, y, w, h);
	c->setClsColor(Vector(0, 0, 0));
	c->setClsMode(true, true);
	return insertEntity(c, p);
}

void  bbCameraZoom(Camera* c, float zoom) {
	debugCamera(c, "CameraZoom");
	c->setZoom(zoom);
}

void  bbCameraRange(Camera* c, float nr, float fr) {
	debugCamera(c, "CameraRange");
	c->setRange(nr, fr);
}

float bbGetCameraRangeNear(Camera* c) {
	debugCamera(c, "GetCameraRangeNear");
	return c->getFrustumNear();
}

float bbGetCameraRangeFar(Camera* c) {
	debugCamera(c, "GetCameraRangeFar");
	return c->getFrustumFar();
}

void  bbCameraClsColor(Camera* c, float r, float g, float b, float a) {
	debugCamera(c, "CameraClsColor");
	c->setClsColor(Vector(r * ctof, g * ctof, b * ctof), a);
}

void  bbCameraClsMode(Camera* c, int cls_color, int cls_zbuffer) {
	debugCamera(c, "CameraClsMode");
	c->setClsMode(cls_color ? true : false, cls_zbuffer ? true : false);
}

void  bbCameraProjMode(Camera* c, int mode) {
	debugCamera(c, "CameraProjMode");
	c->setProjMode(mode);
}

void  bbCameraViewport(Camera* c, int x, int y, int w, int h) {
	debugCamera(c, "CameraViewport");
	c->setViewport(x, y, w, h);
}

void  bbCameraFogRange(Camera* c, float nr, float fr) {
	debugCamera(c, "CameraFogRange");
	c->setFogRange(nr, fr);
}

float bbGetCameraFogRangeNear(Camera* c) {
	debugCamera(c, "GetCameraFogRangeNear");
	return c->getFogNear();
}

float bbGetCameraFogRangeFar(Camera* c) {
	debugCamera(c, "GetCameraFogRangeFar");
	return c->getFogFar();
}

void  bbCameraFogDensity(Camera* c, float den) {
	debugCamera(c, "CameraFogDensity");
	c->setFogDensity(den);
}

void  bbCameraFogColor(Camera* c, float r, float g, float b) {
	debugCamera(c, "CameraFogColor");
	c->setFogColor(Vector(r * ctof, g * ctof, b * ctof));
}

void  bbCameraFogMode(Camera* c, int mode) {
	debugCamera(c, "CameraFogMode");
	c->setFogMode(mode);
}

#ifdef USING_LAME_FEATURES
void bbCameraCullMode(Camera* c, int mode) {
	debugCamera(c, "CameraCullMode");
	c->setCullMode(mode);
}

void bbCameraDepthBias(Camera* c, float bias, float slope) {
	debugCamera(c, "CameraDepthBias");
	c->setDepthBias(bias, slope);
}

void bbCameraReverseZ(Camera* c, int enable) {
	debugCamera(c, "CameraReverseZ");
	c->setReverseZ(enable);
}

void bbCameraColorWrite(Camera* c, int enable) {
	debugCamera(c, "CameraColorWrite");
	c->setColorWrite(enable);
}

Matrix* bbCameraMatrix(Camera* c, int typ, float tween) {
	debugCamera(c, "CameraMatrix");
	static Matrix mat;
	mat = c->getRenderTform().m;
	return &mat;
}

void bbSetScissorRect(int enable, int x, int y, int width, int height) {
	debug3d("SetScissorRect");
	sdl_scene->setScissorRect(enable != 0, x, y, width, height);
}

void bbSetTextureDivisor(int div) {
	debug3d("SetTextureDivisor");
	sdl_scene->setTextureDivisor(div);
}
#endif

int  bbCameraProject(Camera* c, float x, float y, float z) {
	debugCamera(c, "CameraProject");
	Vector v = -c->getWorldTform() * Vector(x, y, z);
	const Frustum& f = c->getFrustum();
	if (c->getProjMode() == Camera::PROJ_ORTHO) {
		int vp_x, vp_y, vp_w, vp_h;
		c->getViewport(&vp_x, &vp_y, &vp_w, &vp_h);
		float nr = c->getFrustumNear();
		float nr_w = c->getFrustumWidth();
		float nr_h = c->getFrustumHeight();
		::projected = Vector((v.x / nr_w + .5f) * vp_w, (.5f - v.y / nr_h) * vp_h, nr);
		return 1;
	}
	if (v.z > 0) {
		float fr = +f.getPlane(Frustum::PLANE_FAR).d;
		if (v.z <= fr) {
			int vp_x, vp_y, vp_w, vp_h;
			c->getViewport(&vp_x, &vp_y, &vp_w, &vp_h);
			float nr = c->getFrustumNear();
			float nr_w = c->getFrustumWidth();
			float nr_h = c->getFrustumHeight();
			::projected = Vector(
				(v.x * nr / v.z / nr_w + .5f) * vp_w,
				(.5f - v.y * nr / v.z / nr_h) * vp_h, nr);
			return 1;
		}
	}
	::projected = Vector();
	return 0;
}

float  bbProjectedX() {
	return ::projected.x;
}

float  bbProjectedY() {
	return ::projected.y;
}

float  bbProjectedZ() {
	return ::projected.z;
}

static Object* doPick(const Line& l, float radius) {
	picked.collision.time = 1;
	return world->traceRay(l, radius, &picked);
}

Entity* bbCameraPick(Camera* c, float x, float y) {
	debugCamera(c, "CameraPick");

	int vp_x, vp_y, vp_w, vp_h;
	c->getViewport(&vp_x, &vp_y, &vp_w, &vp_h);
	float nr = c->getFrustumNear();
	float fr = c->getFrustumFar();
	float nr_w = c->getFrustumWidth();
	float nr_h = c->getFrustumHeight();

	x = ((x / vp_w) - .5f) * nr_w;
	y = (.5f - (y / vp_h)) * nr_h;

	Line l;
	if (c->getProjMode() == Camera::PROJ_ORTHO) {
		l = c->getWorldTform() * Line(Vector(x, y, 0), Vector(0, 0, fr));	//x,y,fr) );
	}
	else {
		x /= nr; y /= nr;
		l = c->getWorldTform() * Line(Vector(), Vector(x * fr, y * fr, fr));
	}

	return doPick(l, 0);
}

Entity* bbLinePick(float x, float y, float z, float dx, float dy, float dz, float radius) {
	debug3d("LinePick");

	Line l(Vector(x, y, z), Vector(dx, dy, dz));

	return doPick(l, radius);
}

Entity* bbEntityPick(Object* src, float range) {
	debugEntity(src, "EntityPick");

	Line l(src->getWorldPosition(), src->getWorldTform().m.k * range);

	return doPick(l, 0);
}

int  bbEntityVisible(Object* src, Object* dest) {
	debugObject(src, "EntityVisible");
	debugObject(dest, "EntityVisible");
	return world->checkLOS(src, dest) ? 1 : 0;
}

int  bbEntityInView(Entity* e, Camera* c) {
	debugEntity(e, "EntityInView");
	debugCamera(c, "EntityInView");
	if (Model* p = e->getModel()) {
		if (MeshModel* m = p->getMeshModel()) {
			const Box& b = m->getBox();
			Transform t = -c->getWorldTform() * e->getWorldTform();
			Vector p[] = {
				t * b.corner(0),t * b.corner(1),t * b.corner(2),t * b.corner(3),
				t * b.corner(4),t * b.corner(5),t * b.corner(6),t * b.corner(7)
			};
			return c->getFrustum().cull(p, 8);
		}
	}
	Vector p[] = { -c->getWorldTform() * e->getWorldPosition() };
	return c->getFrustum().cull(p, 1);
}

float  bbPickedX() {
	return picked.coords.x;
}

float  bbPickedY() {
	return picked.coords.y;
}

float  bbPickedZ() {
	return picked.coords.z;
}

float  bbPickedNX() {
	return picked.collision.normal.x;
}

float  bbPickedNY() {
	return picked.collision.normal.y;
}

float  bbPickedNZ() {
	return picked.collision.normal.z;
}

float  bbPickedTime() {
	return picked.collision.time;
}

Object* bbPickedEntity() {
	return picked.with;
}

void* bbPickedSurface() {
	return picked.collision.surface;
}

int  bbPickedTriangle() {
	return picked.collision.index;
}

////////////////////
// LIGHT COMMANDS //
////////////////////
Entity* bbCreateLight(int type, Entity* p) {
	debugParent(p, "CreateLight");
	Light* t = new Light(type);
	return insertEntity(t, p);
}

void  bbLightColor(Light* light, float r, float g, float b) {
	debugLight(light, "LightColor");
	light->setColor(Vector(r * ctof, g * ctof, b * ctof));
}

void  bbLightRange(Light* light, float range) {
	debugLight(light, "LightRange");
	light->setRange(range);
}

#ifdef USING_LAME_FEATURES
float bbGetLightRange(Light* light) {
	debugLight(light, "GetLightRange");
	return light->getGxLight()->d3d_light.Range;
}
#endif

void  bbLightConeAngles(Light* light, float inner, float outer) {
	debugLight(light, "LightConeAngles");
	inner *= dtor;
	outer *= dtor;
	if (inner < 0) inner = 0;
	else if (inner > PI) inner = PI;
	if (outer < inner) outer = inner;
	else if (outer > PI) outer = PI;
	light->setConeAngles(inner, outer);
}

////////////////////
// PIVOT COMMANDS //
////////////////////
Entity* bbCreatePivot(Entity* p) {
	debugParent(p, "CreatePivot");
	Pivot* t = new Pivot();
	return insertEntity(t, p);
}

/////////////////////
// SPRITE COMMANDS //
/////////////////////
Entity* bbCreateSprite(Entity* p) {
	debugParent(p, "CreateSprite");
	Sprite* s = new Sprite();
	s->setFX(sdlScene::FX_FULLBRIGHT);
	return insertEntity(s, p);
}

Entity* bbLoadSprite(BBStr* file, int flags, Entity* p) {
	debugParent(p, "LoadSprite");
	Texture t(*file, flags);
	delete file; 
	if (!t.getCanvas(0)) return 0;
	Sprite* s = new Sprite();
	s->setTexture(0, t, 0);
	s->setFX(sdlScene::FX_FULLBRIGHT);

	if (flags & sdlCanvas::CANVAS_TEX_MASK) s->setBlend(sdlScene::BLEND_REPLACE);
	else if (flags & sdlCanvas::CANVAS_TEX_ALPHA) s->setBlend(sdlScene::BLEND_ALPHA);
	else s->setBlend(sdlScene::BLEND_ADD);

	return insertEntity(s, p);
}

void  bbRotateSprite(Sprite* s, float angle) {
	debugSprite(s, "RotateSprite");
	s->setRotation(angle * dtor);
}

void  bbScaleSprite(Sprite* s, float x, float y) {
	debugSprite(s, "ScaleSprite");
	s->setScale(x, y);
}

void  bbHandleSprite(Sprite* s, float x, float y) {
	debugSprite(s, "HandleSprite");
	s->setHandle(x, y);
}

void  bbSpriteViewMode(Sprite* s, int mode) {
	debugSprite(s, "SpriteViewMode");
	s->setViewmode(mode);
}

/////////////////////
// MIRROR COMMANDS //
/////////////////////
Entity* bbCreateMirror(Entity* p) {
	debugParent(p, "CreateMirror");
	Mirror* t = new Mirror();
	return insertEntity(t, p);
}

////////////////////
// PLANE COMMANDS //
////////////////////
Entity* bbCreatePlane(int segs, Entity* p) {
	debugParent(p, "CreatePlane");
	if (segs < 1 || segs>20) ErrorLog("CreatePlane", MultiLang::illegal_number_segments);
	PlaneModel* t = new PlaneModel(segs);
	return insertEntity(t, p);
}

////////////////////
// DECAL COMMANDS //
////////////////////
static int projectDecalTree(MeshModel* dest, const Brush& b, Entity* e, const Transform& box) {
	int n = 0;
	if (Model* mo = e->getModel()) {
		if (MeshModel* src = mo->getMeshModel()) {
			n += MeshUtil::projectDecal(dest, b, src, e->getWorldTform(), box);
		}
	}
	for (Entity* c = e->children(); c; c = c->successor()) {
		n += projectDecalTree(dest, b, c, box);
	}
	return n;
}

Entity* bbCreateDecal(Texture* tex, Entity* p) {
	debugParent(p, "CreateDecal");
	if (tex) debugTexture(tex, "CreateDecal");
	MeshModel* m = new MeshModel();
	if (tex) m->setTexture(0, *tex, 0);
	m->setBlend(sdlScene::BLEND_ALPHA);
	return insertEntity(m, p);
}

void bbProjectDecal(MeshModel* decal, Entity* source) {
	debugMesh(decal, "ProjectDecal");
	if (!source) { ErrorLog("ProjectDecal", MultiLang::parent_entity_not_exist); return; }
	debugEntity(source, "ProjectDecal");
	projectDecalTree(decal, decal->getBrush(), source, decal->getWorldTform());
}

void bbClearDecal(MeshModel* decal) {
	debugMesh(decal, "ClearDecal");
	const MeshModel::SurfaceList& surfs = decal->getSurfaces();
	for (size_t k = 0; k < surfs.size(); ++k) surfs[k]->clear(true, true);
}

//////////////////
// MD2 COMMANDS //
//////////////////
Entity* bbLoadMD2(BBStr* file, Entity* p) {
	debugParent(p, "LoadMD2");
	std::string name = *file;
	MD2Model* t = new MD2Model(name); delete file;
	if (!t->getValid()) { delete t; return 0; }
	Entity* r = insertEntity(t, p);
	nameEntityFromFile(r, name);
	return r;
}

void  bbAnimateMD2(MD2Model* m, int mode, float speed, int first, int last, float trans) {
	debugMD2(m, "AnimateMD2");
	m->startMD2Anim(first, last, mode, speed, trans);
}

float  bbMD2AnimTime(MD2Model* m) {
	debugMD2(m, "MD2AnimTime");
	return m->getMD2AnimTime();
}

int  bbMD2AnimLength(MD2Model* m) {
	debugMD2(m, "MD2AnimLength");
	return m->getMD2AnimLength();
}

int  bbMD2Animating(MD2Model* m) {
	debugMD2(m, "MD2Animating");
	return m->getMD2Animating();
}

//////////////////
// BSP Commands //
//////////////////
Entity* bbLoadBSP(BBStr* file, float gam, Entity* p) {
	debugParent(p, "LoadBSP");
	std::string name = *file;
	CachedTexture::setPath(filenamepath(name));
	Q3BSPModel* t = new Q3BSPModel(name, gam); delete file;
	CachedTexture::setPath("");

	if (!t->isValid()) { delete t; return 0; }

	Entity* r = insertEntity(t, p);
	nameEntityFromFile(r, name);
	return r;
}

void  bbBSPAmbientLight(Q3BSPModel* t, float r, float g, float b) {
	debugBSP(t, "BSPAmbientLight");
	t->setAmbient(Vector(r * ctof, g * ctof, b * ctof));
}

void  bbBSPLighting(Q3BSPModel* t, int lmap) {
	debugBSP(t, "BSPLighting");
	t->setLighting(!!lmap);
}

//////////////////////
// TERRAIN COMMANDS //
//////////////////////
static float terrainHeight(Terrain* t, float x, float z) {
	int ix = floor(x);
	int iz = floor(z);
	float tx = x - ix, tz = z - iz;
	float h0 = t->getHeight(ix, iz);
	float h1 = t->getHeight(ix + 1, iz);
	float h2 = t->getHeight(ix, iz + 1);
	float h3 = t->getHeight(ix + 1, iz + 1);
	float ha = (h1 - h0) * tx + h0, hb = (h3 - h2) * tx + h2;
	float h = (hb - ha) * tz + ha;
	return h;
}

static Vector terrainVector(Terrain* t, float x, float y, float z) {
	Vector v = -t->getWorldTform() * Vector(x, y, z);
	return t->getWorldTform() * Vector(v.x, terrainHeight(t, v.x, v.z), v.z);
}

Entity* bbCreateTerrain(int n, Entity* p) {
	debugParent(p, "CreateTerrain");
	if (n < 1 || n > 4096) { ErrorLog("CreateTerrain", MultiLang::illegal_terrain_size); return 0; }
	int shift = 0;
	while ((1 << shift) < n) ++shift;
	if ((1 << shift) != n) { ErrorLog("CreateTerrain", MultiLang::illegal_terrain_size); return 0; }
	Terrain* t = new Terrain(shift);
	return insertEntity(t, p);
}

Entity* bbLoadTerrain(BBStr* file, Entity* p) {
	debugParent(p, "LoadTerrain");
	sdlCanvas* c = sdl_graphics->loadCanvas(*file, sdlCanvas::CANVAS_HIGHCOLOR);
	if (!c) { ErrorLog("LoadTerrain", MultiLang::unable_load_heightmap); return 0; }
	int w = c->getWidth(), h = c->getHeight();
	if (w != h) { sdl_graphics->freeCanvas(c); ErrorLog("LoadTerrain", MultiLang::terrain_must_be_square); return 0; }
	int shift = 0;
	while ((1 << shift) < w) ++shift;
	if ((1 << shift) != w || shift > 12) { sdl_graphics->freeCanvas(c); ErrorLog("LoadTerrain", MultiLang::illegal_terrain_size); return 0; }
	Terrain* t = new Terrain(shift);
	c->lock();
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			int rgb = c->getPixelFast(x, y);
			int r = (rgb >> 16) & 0xff, g = (rgb >> 8) & 0xff, b = rgb & 0xff;
			float fp = (r > g ? (r > b ? r : b) : (g > b ? g : b)) / 255.0f;
			t->setHeight(x, h - 1 - y, fp, false);
		}
	}
	c->unlock();
	sdl_graphics->freeCanvas(c);
	return insertEntity(t, p);
}

void  bbTerrainDetail(Terrain* t, int n, int m) {
	debugTerrain(t, "TerrainDetail");
	t->setDetail(n, !!m);
}

void  bbTerrainShading(Terrain* t, int enable) {
	debugTerrain(t, "TerrainShading");
	t->setShading(!!enable);
}

float  bbTerrainX(Terrain* t, float x, float y, float z) {
	debugTerrain(t, "TerrainX");
	return terrainVector(t, x, y, z).x;
}

float  bbTerrainY(Terrain* t, float x, float y, float z) {
	debugTerrain(t, "TerrainY");
	return terrainVector(t, x, y, z).y;
}

float  bbTerrainZ(Terrain* t, float x, float y, float z) {
	debugTerrain(t, "TerrainZ");
	return terrainVector(t, x, y, z).z;
}

int  bbTerrainSize(Terrain* t) {
	debugTerrain(t, "TerrainSize");
	return t->getSize();
}

float  bbTerrainHeight(Terrain* t, int x, int z) {
	debugTerrain(t, "TerrainHeight");
	return t->getHeight(x, z);
}

void  bbModifyTerrain(Terrain* t, int x, int z, float h, int realtime) {
	debugTerrain(t, "ModifyTerrain");
	t->setHeight(x, z, h, !!realtime);
}

////////////////////
// AUDIO COMMANDS //
////////////////////
Entity* bbCreateListener(Entity* p, float roll, float dopp, float dist) {
	debugParent(p, "CreateListener");
	if (listener) ErrorLog("CreateListener", MultiLang::listener_already_created);
	listener = new Listener(roll, dopp, dist);
	return insertEntity(listener, p);
}

sdlChannel* bbEmitSound(sdlSound* sound, Object* o) {
	debugObject(o, "CreateListener");
	if (!listener) ErrorLog("CreateListener", MultiLang::no_listener_created);
	return o->emitSound(sound);
}

/////////////////////
// ENTITY COMMANDS //
/////////////////////
Entity* bbCopyEntity(Entity* e, Entity* p) {
	debugEntity(e, "CopyEntity");
	debugParent(p, "CopyEntity");
	Entity* t = e->getObject()->copy();
	if (!t) return 0;
	return insertEntity(t, p);
}

void  bbFreeEntity(Entity* e) {
	if (!e) return;
	cancelPendingEntity(e);
	debugEntity(e, "FreeEntity");
	erase(e);
	delete e;
}


int bbEntityExist(Entity* e) {
	return entityIsAlive(e) ? 1 : 0;
}

void  bbHideEntity(Entity* e) {
	VALIDATE_ENTITY_VOID(e, "HideEntity");
	e->setEnabled(false);
	e->setVisible(false);
}

void  bbShowEntity(Entity* e) {
	VALIDATE_ENTITY_VOID(e, "ShowEntity");
	e->setVisible(true);
	e->setEnabled(true);
	e->getObject()->reset();
}

int bbEntityHidden(Entity* e) {
	VALIDATE_ENTITY_RET(e, "EntityHidden", 0);
	return !e->visible();
}

void  bbEntityParent(Entity* e, Entity* p, int global) {
	debugEntity(e, "EntityParent");
	debugParent(p, "EntityParent");
	Entity* t = p;
	while (t) {
		if (t == e) {
			ErrorLog("EntityParent", MultiLang::entity_cannot_parented_itself);
		}
		t = t->getParent();
	}

	if (e->getParent() == p) return;

	if (global) {
		Transform t = e->getWorldTform();
		e->setParent(p);
		e->setWorldTform(t);
	}
	else {
		e->setParent(p);
		e->getObject()->reset();
	}
}

int  bbCountChildren(Entity* e) {
	debugEntity(e, "CountChildren");
	int n = 0;
	for (Entity* p = e->children(); p; p = p->successor()) ++n;
	return n;
}

Entity* bbGetChild(Entity* e, int index) {
	debugEntity(e, "GetChild");
	Entity* p = e->children();
	while (--index && p) p = p->successor();
	return p;
}

Entity* bbFindChild(Entity* e, BBStr* t) {
	debugEntity(e, "FindChild");
	e = findChild(e, *t);
	delete t;
	return e;
}

#ifdef USING_LAME_FEATURES
Entity* bbFindMesh(BBStr* file) {
	std::string f = *file;
	delete file;
	std::string base = filenamefile(f);
	for (auto& kv : entity_map) {
		if (!kv.second.alive) continue;
		if (kv.second.filename == f || kv.second.filename == base || kv.second.name == base) {
			Model* mm = kv.first->getModel();
			if (mm && mm->getMeshModel()) return kv.first;
		}
	}
	return 0;
}
#endif

////////////////////////
// ANIMATION COMMANDS //
////////////////////////
int  bbLoadAnimSeq(Object* o, BBStr* f) {
	debugObject(o, "LoadAnimSeq");
	if (Animator* anim = o->getAnimator()) {
		Entity* t = loadEntity(f->c_str(), MeshLoader::HINT_ANIMONLY);
		delete f;
		if (t) {
			if (Animator* p = t->getObject()->getAnimator()) {
				anim->addSeqs(p);
			}
			delete t;
		}
		return anim->numSeqs() - 1;
	}
	else {
		delete f;
	}
	return -1;
}

void  bbSetAnimTime(Object* o, float time, int seq) {
	debugObject(o, "SetAnimTime");
	if (Animator* anim = o->getAnimator()) {
		anim->setAnimTime(time, seq);
	}
	else {
		ErrorLog("SetAnimTime", MultiLang::entity_no_animations);
	}
}

void  bbAnimate(Object* o, int mode, float speed, int seq, float trans) {
	debugObject(o, "Animate");
	if (Animator* anim = o->getAnimator()) {
		anim->animate(mode, speed, seq, trans);
	}
	else {
		ErrorLog("Animate", MultiLang::entity_no_animations);
	}
}

void  bbSetAnimKey(Object* o, int frame, int pos_key, int rot_key, int scl_key) {
	debugObject(o, "SetAnimKey");
	Animation anim = o->getAnimation();
	if (pos_key) anim.setPositionKey(frame, o->getLocalPosition());
	if (rot_key) anim.setRotationKey(frame, o->getLocalRotation());
	if (scl_key) anim.setScaleKey(frame, o->getLocalScale());
	o->setAnimation(anim);
}

int  bbExtractAnimSeq(Object* o, int first, int last, int seq) {
	debugObject(o, "ExtractAnimSeq");
	if (Animator* anim = o->getAnimator()) {
		anim->extractSeq(first, last, seq);
		return anim->numSeqs() - 1;
	}
	return -1;
}

int  bbAddAnimSeq(Object* o, int length) {
	debugObject(o, "AddAnimSeq");
	Animator* anim = o->getAnimator();
	if (anim) {
		anim->addSeq(length);
	}
	else {
		anim = new Animator(o, length);
		o->setAnimator(anim);
	}
	return anim->numSeqs() - 1;
}

int  bbAnimSeq(Object* o) {
	debugObject(o, "AnimSeq");
	if (Animator* anim = o->getAnimator()) return anim->animSeq();
	return -1;
}

float  bbAnimTime(Object* o) {
	debugObject(o, "AnimTime");
	if (Animator* anim = o->getAnimator()) return anim->animTime();
	return -1;
}

int  bbAnimLength(Object* o) {
	debugObject(o, "AnimLength");
	if (Animator* anim = o->getAnimator()) return anim->animLen();
	return -1;
}

int  bbAnimating(Object* o) {
	debugObject(o, "Animating");
	if (Animator* anim = o->getAnimator()) return anim->animating();
	return 0;
}

int  bbBlendAnim(Object* o, int seq, float weight, int mode, float speed, float fade, int additive, int ref) {
	debugObject(o, "BlendAnim");
	if (Animator* anim = o->getAnimator()) {
		return anim->blend(seq, weight, mode, speed, fade, additive != 0, ref);
	}
	ErrorLog("BlendAnim", MultiLang::entity_no_animations);
	return -1;
}

void  bbStopAnimBlend(Object* o, int seq) {
	debugObject(o, "StopAnimBlend");
	if (Animator* anim = o->getAnimator()) {
		anim->stopBlend(seq);
	}
	else {
		ErrorLog("StopAnimBlend", MultiLang::entity_no_animations);
	}
}

float  bbAnimBlendWeight(Object* o, int seq) {
	debugObject(o, "AnimBlendWeight");
	if (Animator* anim = o->getAnimator()) return anim->blendWeight(seq);
	return 0;
}

int  bbCountAnimBlends(Object* o) {
	debugObject(o, "CountAnimBlends");
	if (Animator* anim = o->getAnimator()) return anim->numBlends();
	return 0;
}

////////////////////////////////
// ENTITY SPECIAL FX COMMANDS //
////////////////////////////////
void  bbPaintEntity(Model* m, Brush* b) {
	debugModel(m, "PaintEntity");
	debugBrush(b, "PaintEntity");
	m->setBrush(*b);
}

void  bbEntityColor(Model* m, float r, float g, float b) {
	debugModel(m, "EntityColor");
	m->setColor(Vector(r * ctof, g * ctof, b * ctof));
}

void  bbEntityAlpha(Model* m, float alpha) {
	debugModel(m, "EntityAlpha");
	m->setAlpha(alpha);
}

void  bbEntityShininess(Model* m, float shininess) {
	debugModel(m, "EntityShininess");
	m->setShininess(shininess);
}

#ifdef USING_LAME_FEATURES
void bbEntityMaterial(Model* m, float roughness, float metallic) {
	debugModel(m, "EntityMaterial");
	m->setMaterial(roughness, metallic);
}
#endif

void  bbEntityTexture(Model* m, Texture* t, int frame, int index) {
	debugModel(m, "EntityTexture");
	debugTexture(t, "EntityTexture");
	m->setTexture(index, *t, frame);
}

void  bbEntityBlend(Model* m, int blend) {
	debugModel(m, "EntityBlend");
	m->setBlend(blend);
}

void  bbEntityFX(Model* m, int fx) {
	debugModel(m, "EntityFX");
	m->setFX(fx);
}

int bbEntityInstancing(Model* m, int enable) {
	debugModel(m, "EntityInstancing");
	m->setInstancingOptIn(!!enable);
	return m->supportsInstancing() ? 1 : 0;
}

#ifdef USING_LAME_FEATURES
int bbEntityColorR(Model* m) {
	debugModel(m, "EntityColorR");
	return (int)(m->getBrush().getColor().x * 255.0f);
}

int bbEntityColorG(Model* m) {
	debugModel(m, "EntityColorG");
	return (int)(m->getBrush().getColor().y * 255.0f);
}

int bbEntityColorB(Model* m) {
	debugModel(m, "EntityColorB");
	return (int)(m->getBrush().getColor().z * 255.0f);
}

float bbGetEntityAlpha(Model* m) {
	debugModel(m, "GetEntityAlpha");
	return m->getBrush().getAlpha();
}

int bbGetEntityBlend(Model* m) {
	debugModel(m, "GetEntityBlend");
	return m->getBrush().getBlend();
}
#endif

void  bbEntityAutoFade(Model* m, float nr, float fr) {
	debugModel(m, "EntityAutoFade");
	m->setAutoFade(nr, fr);
}

static bool canOrder(Entity* e) {
	if (e->getModel() || e->getCamera()) return true;
	for (Entity* c = e->children(); c; c = c->successor()) {
		if (canOrder(c)) return true;
	}
	return false;
}

void  bbEntityOrder(Object* o, int n) {
	debugEntity(o, "EntityOrder");
	if (!canOrder(o)) {
		ErrorLog("EntityOrder", MultiLang::entity_not_model_or_camera);
	}
	o->setOrder(n);
}

//////////////////////////////
// ENTITY PROPERTY COMMANDS //
//////////////////////////////
float  bbEntityX(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityX", 0.0f);
	return global ? e->getWorldPosition().x : e->getLocalPosition().x;
}

float  bbEntityY(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityY", 0.0f);
	return global ? e->getWorldPosition().y : e->getLocalPosition().y;
}

float  bbEntityZ(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityZ", 0.0f);
	return global ? e->getWorldPosition().z : e->getLocalPosition().z;
}

float  bbEntityPitch(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityPitch", 0.0f);
	return quatPitch(global ? e->getWorldRotation() : e->getLocalRotation()) * rtod;
}

float  bbEntityYaw(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityYaw", 0.0f);
	return quatYaw(global ? e->getWorldRotation() : e->getLocalRotation()) * rtod;
}

float  bbEntityRoll(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityRoll", 0.0f);
	return quatRoll(global ? e->getWorldRotation() : e->getLocalRotation()) * rtod;
}

float  bbEntityScaleX(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityScaleX", 0.0f);
	return global ? e->getWorldScale().x : e->getLocalScale().x;
}

float  bbEntityScaleY(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityScaleY", 0.0f);
	return global ? e->getWorldScale().y : e->getLocalScale().y;
}

float  bbEntityScaleZ(Entity* e, int global) {
	VALIDATE_ENTITY_RET(e, "EntityScaleZ", 0.0f);
	return global ? e->getWorldScale().z : e->getLocalScale().z;
}

float  bbGetMatElement(Entity* e, int row, int col) {
	VALIDATE_ENTITY_RET(e, "GetMatElement", 0.0f);
	return row < 3 ? e->getWorldTform().m[row][col] : e->getWorldTform().v[col];
}

void  bbTFormPoint(float x, float y, float z, Entity* src, Entity* dest) {
	if (src) debugEntity(src, "TFormPoint");
	if (dest) debugEntity(dest, "TFormPoint");
	tformed = Vector(x, y, z);
	if (src) tformed = src->getWorldTform() * tformed;
	if (dest) tformed = -dest->getWorldTform() * tformed;
}

void  bbTFormVector(float x, float y, float z, Entity* src, Entity* dest) {
	if (src) debugEntity(src, "TFormVector");
	if (dest) debugEntity(dest, "TFormVector");
	tformed = Vector(x, y, z);
	if (src) tformed = src->getWorldTform().m * tformed;
	if (dest) tformed = -dest->getWorldTform().m * tformed;
}

void  bbTFormNormal(float x, float y, float z, Entity* src, Entity* dest) {
	if (src) debugEntity(src, "TFormNormal");
	if (dest) debugEntity(dest, "TFormNormal");
	tformed = Vector(x, y, z);
	if (src) tformed = (src->getWorldTform().m).cofactor() * tformed;
	if (dest) tformed = (-dest->getWorldTform().m).cofactor() * tformed;
	tformed.normalize();
}

float  bbTFormedX() {
	return tformed.x;
}

float  bbTFormedY() {
	return tformed.y;
}

float  bbTFormedZ() {
	return tformed.z;
}

float  bbVectorYaw(float x, float y, float z) {
	return Vector(x, y, z).yaw() * rtod;
}

float  bbVectorPitch(float x, float y, float z) {
	return Vector(x, y, z).pitch() * rtod;
}

float  bbDeltaYaw(Entity* src, Entity* dest) {
	float x = src->getWorldTform().m.k.yaw();
	float y = (dest->getWorldTform().v - src->getWorldTform().v).yaw();
	float d = y - x;
	if (d < -PI) d += TWOPI;
	else if (d >= PI) d -= TWOPI;
	return d * rtod;
}

float  bbDeltaPitch(Entity* src, Entity* dest) {
	float x = src->getWorldTform().m.k.pitch();
	float y = (dest->getWorldTform().v - src->getWorldTform().v).pitch();
	float d = y - x;
	if (d < -PI) d += TWOPI;
	else if (d >= PI) d -= TWOPI;
	return d * rtod;
}

///////////////////////////////
// ENTITY COLLISION COMMANDS //
///////////////////////////////
void  bbResetEntity(Object* o) {
	debugObject(o, "ResetEntity");
	o->reset();
}

static void entityType(Entity* e, int type) {
	e->getObject()->setCollisionType(type);
	e->getObject()->reset();
	for (Entity* p = e->children(); p; p = p->successor()) {
		entityType(p, type);
	}
}

void  bbEntityType(Object* o, int type, int recurs) {
	debugObject(o, "EntityType");
	if (type < 0 || type > 999) ErrorLog("EntityType", MultiLang::entitytype_id_range);
	if (recurs) entityType(o, type);
	else {
		o->setCollisionType(type);
		o->reset();
	}
}

void  bbEntityPickMode(Object* o, int mode, int obs) {
	debugObject(o, "EntityPickMode");
	o->setPickGeometry(mode);
	o->setObscurer(!!obs);
}

Entity* bbGetParent(Entity* e) {
	debugEntity(e, "GetParent");
	return e->getParent();
}

int  bbGetEntityType(Object* o) {
	debugObject(o, "GetEntityType");
	return o->getCollisionType();
}

#ifdef USING_LAME_FEATURES
void bbMaskEntity(Object* o, int mask) {
	debugObject(o, "MaskEntity");
	o->setMask(mask);
}

int bbEntityMask(Object* o) {
	debugObject(o, "EntityMask");
	return o->getMask();
}
#endif

void  bbEntityRadius(Object* o, float x_radius, float y_radius) {
	debugObject(o, "EntityRadius");
	Vector radii(x_radius, y_radius ? y_radius : x_radius, x_radius);
	o->setCollisionRadii(radii);
}

void  bbEntityBox(Object* o, float x, float y, float z, float w, float h, float d) {
	debugObject(o, "EntityBox");
	Box b(Vector(x, y, z));
	b.update(Vector(x + w, y + h, z + d));
	o->setCollisionBox(b);
}

#ifdef USING_LAME_FEATURES
void bbGetEntityBox(Object* o, float* x, float* y, float* z, float* width, float* height, float* depth) {
	debugObject(o, "GetEntityBox");
	const Box& b = o->getCollisionBox();
	if (x) *x = b.a.x;
	if (y) *y = b.a.y;
	if (z) *z = b.a.z;
	if (width) *width = b.b.x - b.a.x;
	if (height) *height = b.b.y - b.a.y;
	if (depth) *depth = b.b.z - b.a.z;
}

void bbGetEntityPickMode(Object* o, int* pickGeometry, int* obscurer) {
	debugObject(o, "GetEntityPickMode");
	if (pickGeometry) *pickGeometry = o->getPickGeometry();
	if (obscurer) *obscurer = o->getObscurer() ? 1 : 0;
}
#endif

Object* bbEntityCollided(Object* o, int type) {
	debugObject(o, "EntityCollided");
	Object::Collisions::const_iterator it;
	const Object::Collisions& c = o->getCollisions();
	for (it = c.begin(); it != c.end(); ++it) {
		const ObjCollision* cc = *it;
		if (cc->with->getCollisionType() == type) return cc->with;
	}
	return 0;
}

int  bbCountCollisions(Object* o) {
	debugObject(o, "CountCollisions");
	return o->getCollisions().size();
}

float  bbCollisionX(Object* o, int index) {
	debugColl(o, "CollisionX", index);
	return o->getCollisions()[index - 1]->coords.x;
}

float  bbCollisionY(Object* o, int index) {
	debugColl(o, "CollisionY", index);
	return o->getCollisions()[index - 1]->coords.y;
}

float  bbCollisionZ(Object* o, int index) {
	debugColl(o, "CollisionZ", index);
	return o->getCollisions()[index - 1]->coords.z;
}

float  bbCollisionNX(Object* o, int index) {
	debugColl(o, "CollisionNX", index);
	return o->getCollisions()[index - 1]->collision.normal.x;
}

float  bbCollisionNY(Object* o, int index) {
	debugColl(o, "CollisionNY", index);
	return o->getCollisions()[index - 1]->collision.normal.y;
}

float  bbCollisionNZ(Object* o, int index) {
	debugColl(o, "CollisionNZ", index);
	return o->getCollisions()[index - 1]->collision.normal.z;
}

float  bbCollisionTime(Object* o, int index) {
	debugColl(o, "CollisionTime", index);
	return o->getCollisions()[index - 1]->collision.time;
}

Object* bbCollisionEntity(Object* o, int index) {
	debugColl(o, "CollisionEntity", index);
	return o->getCollisions()[index - 1]->with;
}

void* bbCollisionSurface(Object* o, int index) {
	debugColl(o, "CollisionSurface", index);
	return o->getCollisions()[index - 1]->collision.surface;
}

int  bbCollisionTriangle(Object* o, int index) {
	debugColl(o, "CollisionTriangle", index);
	return o->getCollisions()[index - 1]->collision.index;
}

float  bbEntityDistance(Entity* src, Entity* dest) {
	debugEntity(src, "EntityDistance");
	debugEntity(dest, "EntityDistance");
	return src->getWorldPosition().distance(dest->getWorldPosition());
}

float  bbEntityDistanceSquared(Entity* src, Entity* dest) {
	debugEntity(src, "EntityDistanceSquared");
	debugEntity(dest, "EntityDistanceSquared");
	return src->getWorldPosition().distanceSqr(dest->getWorldPosition());
}

float  bbDistance(float x1, float x2, float y1, float y2, float z1, float z2) {
	float dx = x2 - x1, dy = y2 - y1, dz = z2 - z1; return sqrtf(dx * dx + dy * dy + dz * dz);
}
float  bbDistanceSquared(float x1, float x2, float y1, float y2, float z1, float z2) {
	float dx = x2 - x1, dy = y2 - y1, dz = z2 - z1; return dx * dx + dy * dy + dz * dz;
}


////////////////////////////////////
// ENTITY TRANSFORMATION COMMANDS //
////////////////////////////////////
void  bbMoveEntity(Entity* e, float x, float y, float z) {
	VALIDATE_ENTITY_VOID(e, "MoveEntity");
	e->setLocalPosition(e->getLocalPosition() + e->getLocalRotation() * Vector(x, y, z));
}

void  bbTurnEntity(Entity* e, float p, float y, float r, int global) {
	VALIDATE_ENTITY_VOID(e, "TurnEntity");
	global ?
		e->setWorldRotation(rotationQuat(p * dtor, y * dtor, r * dtor) * e->getWorldRotation()) :
		e->setLocalRotation(e->getLocalRotation() * rotationQuat(p * dtor, y * dtor, r * dtor));
}

void  bbTranslateEntity(Entity* e, float x, float y, float z, int global) {
	VALIDATE_ENTITY_VOID(e, "TranslateEntity");
	global ?
		e->setWorldPosition(e->getWorldPosition() + Vector(x, y, z)) :
		e->setLocalPosition(e->getLocalPosition() + Vector(x, y, z));
}

void  bbPositionEntity(Entity* e, float x, float y, float z, int global) {
	VALIDATE_ENTITY_VOID(e, "PositionEntity");
	global ?
		e->setWorldPosition(Vector(x, y, z)) :
		e->setLocalPosition(Vector(x, y, z));
}

void  bbScaleEntity(Entity* e, float x, float y, float z, int global) {
	VALIDATE_ENTITY_VOID(e, "ScaleEntity");
	global ?
		e->setWorldScale(Vector(x, y, z)) :
		e->setLocalScale(Vector(x, y, z));
}

void  bbRotateEntity(Entity* e, float p, float y, float r, int global) {
	VALIDATE_ENTITY_VOID(e, "RotateEntity");
	global ?
		e->setWorldRotation(rotationQuat(p * dtor, y * dtor, r * dtor)) :
		e->setLocalRotation(rotationQuat(p * dtor, y * dtor, r * dtor));
}

void  bbPointEntity(Entity* e, Entity* t, float roll) {
	VALIDATE_ENTITY_VOID(e, "PointEntity");
	VALIDATE_ENTITY_VOID(t, "PointEntity");
	Vector v = t->getWorldTform().v - e->getWorldTform().v;
	e->setWorldRotation(rotationQuat(v.pitch(), v.yaw(), roll * dtor));
}

void  bbAlignToVector(Entity* e, float nx, float ny, float nz, int axis, float rate) {
	Vector ax(nx, ny, nz);
	float l = ax.length();
	if (l <= EPSILON) return;
	ax /= l;

	Quat q = e->getWorldRotation();
	Vector tv = (axis == 1) ? q.i() : (axis == 2 ? q.j() : q.k());

	float dp = ax.dot(tv);

	if (dp >= 1 - EPSILON) return;

	if (dp <= -1 + EPSILON) {
		float an = PI * rate / 2;
		Vector cp = (axis == 1) ? q.j() : (axis == 2 ? q.k() : q.i());
		e->setWorldRotation(Quat(cosf(an), cp * sinf(an)) * q);
		return;
	}

	float an = acosf(dp) * rate / 2;
	Vector cp = ax.cross(tv).normalized();
	e->setWorldRotation(Quat(cosf(an), cp * sinf(an)) * q);
}

//////////////////////////
// ENTITY MISC COMMANDS //
//////////////////////////
void  bbNameEntity(Entity* e, BBStr* t) {
	VALIDATE_ENTITY_VOID(e, "NameEntity");
	std::string name = *t;
	delete t;
	e->setName(name);
	auto it = entity_map.find(e);
	if (it != entity_map.end()) {
		it->second.name = name;
	}
}

BBStr* bbEntityName(Entity* e) {
	debugEntity(e, "EntityName");
	return new BBStr(e->getName());
}

#ifdef USING_LAME_FEATURES
BBStr* bbEntityFilename(Entity* e) {
	debugEntity(e, "EntityFilename");
	auto it = entity_map.find(e);
	return new BBStr(it != entity_map.end() ? it->second.filename : "");
}
#endif

BBStr* bbEntityClass(Entity* e) {
	debugEntity(e, "EntityClass");
	if (e->getLight()) return new BBStr("Light");
	else if (e->getCamera()) return new BBStr("Camera");
	else if (e->getMirror()) return new BBStr("Mirror");
	else if (e->getListener()) return new BBStr("Listener");
	else if (Model* t = e->getModel()) {
		if (t->getSprite()) return new BBStr("Sprite");
		else if (t->getTerrain()) return new BBStr("Terrain");
		else if (t->getPlaneModel()) return new BBStr("Plane");
		else if (t->getMeshModel()) return new BBStr("Mesh");
		else if (t->getMD2Model()) return new BBStr("MD2");
		else if (t->getBSPModel()) return new BBStr("BSP");
	}
	return new BBStr("Pivot");
}

void  bbClearWorld(int e, int b, int t, int fx) {
	if (e) {
		cancelAllPending();
		Entity* next;
		int current = g_sceneManager.currentSceneId;
		for (Entity* ent = Entity::orphans(); ent; ent = next) {
			next = ent->successor();
			if (ent->pinned()) continue;
			if (current == 0 || ent->getScene() == current) {
				if (entity_map.find(ent) != entity_map.end()) bbFreeEntity(ent);
				else delete ent;
			}
		}
	}
	if (b) {
		for (auto it = brush_set.begin(); it != brush_set.end(); ) {
			Brush* br = *it++;
			if (br->pinned()) continue;
			bbFreeBrush(br);
		}
	}
	if (t) {
		for (auto it = texture_set.begin(); it != texture_set.end(); ) {
			Texture* tx = *it++;
			if (tx->pinned()) continue;
			bbFreeTexture(tx);
		}
	}
	if (fx) {
		sdl_graphics->clearEffects();
	}
}

void bbPinEntity(Entity* e) {
	VALIDATE_ENTITY_VOID(e, "PinEntity");
	e->setPinned(true);
}

void bbUnpinEntity(Entity* e) {
	VALIDATE_ENTITY_VOID(e, "UnpinEntity");
	e->setPinned(false);
}

void bbPinTexture(Texture* t) {
	debugTexture(t, "PinTexture");
	t->setPinned(true);
}

void bbUnpinTexture(Texture* t) {
	debugTexture(t, "UnpinTexture");
	t->setPinned(false);
}

void bbPinBrush(Brush* b) {
	debugBrush(b, "PinBrush");
	b->setPinned(true);
}

void bbUnpinBrush(Brush* b) {
	debugBrush(b, "UnpinBrush");
	b->setPinned(false);
}

extern std::atomic<int> active_texs;

int  bbActiveTextures() {
	return active_texs.load();
}

// ----- SCENES -----

int bbCreateScene() {
	return g_sceneManager.createScene();
}

void bbSetScene(int id) {
	g_sceneManager.setCurrent(id);
}

void bbClearScene(int id) {
	if (id == 0) return; // dont clear global scene
	Scene* s = g_sceneManager.get(id);
	if (!s) return;
	while (!s->members.empty()) {
		Entity* e = *s->members.begin();
		erase(e);
		delete e;
	}
	delete s;
	g_sceneManager.scenes.erase(id);
	if (g_sceneManager.currentSceneId == id) g_sceneManager.currentSceneId = 0;
}

int bbGetCurrentScene() {
	return g_sceneManager.currentSceneId;
}

int bbSceneExists(int id) {
	return g_sceneManager.get(id) != 0;
}

void blitz3d_open() {
	// MessageBoxA(NULL, "blitz3d_open: entered", "Debug", MB_OK);
	sdl_scene = sdl_graphics->createScene(0);
	// MessageBoxA(NULL, "blitz3d_open: after createScene", "Debug", MB_OK);
	if (!sdl_scene) RTEX(MultiLang::unable_create_gxscene_instance);
	// MessageBoxA(NULL, "blitz3d_open: scene valid", "Debug", MB_OK);
	world = new World();
	// MessageBoxA(NULL, "blitz3d_open: after new World", "Debug", MB_OK);
	::projected = Vector();
	picked.collision = Collision();
	picked.with = 0; picked.coords = Vector();
	Texture::clearFilters();
	Texture::addFilter("", sdlCanvas::CANVAS_TEX_RGB | sdlCanvas::CANVAS_TEX_MIPMAP);
	{
		std::lock_guard<std::mutex> lock(loader_mat_mutex);
		loader_mat_map.clear();
		loader_mat_map["x"] = Transform();
		loader_mat_map["3ds"] = Transform(Matrix(Vector(1, 0, 0), Vector(0, 0, 1), Vector(0, 1, 0)));
		loader_mat_map["fbx"] = Transform();
	}
	listener = 0;
	stats_mode = false;
}

void blitz3d_close() {
	if (!sdl_scene) return;
	sdlScene* scene = sdl_scene;
	bbClearWorld(1, 1, 1, 1);
	Texture::clearFilters();
	{
		std::lock_guard<std::mutex> lock(loader_mat_mutex);
		loader_mat_map.clear();
	}
	delete world;
	sdl_scene = 0;
	if (sdl_graphics) sdl_graphics->freeScene(scene);
	MeshModel::setGpuSkinningEnabled(false);
}

bool blitz3d_create() {
	tri_count = 0;
	sdl_scene = 0; world = 0;
	Model::setInstancingEnabled(false);
	return true;
}

bool blitz3d_destroy() {
	blitz3d_close();
	AsyncModelLoader::instance().stop();
	return true;
}

void blitz3d_link(void (*rtSym)(const char* sym, void* pc)) {
	rtSym("LoaderMatrix$file_ext#xx#xy#xz#yx#yy#yz#zx#zy#zz", bbLoaderMatrix);
	rtSym("HWMultiTex%enable", bbHWMultiTex);
	rtSym("GpuSkinning%enable", bbGpuSkinning);
	rtSym("MeshInstancing%enable", bbMeshInstancing);
	rtSym("%HWTexUnits", bbHWTexUnits);
	rtSym("%GfxDriverCaps3D", bbGfxDriverCaps3D);
	rtSym("WBuffer%enable", bbWBuffer);
	rtSym("Dither%enable", bbDither);
	rtSym("AntiAlias%enable", bbAntiAlias);
	rtSym("WireFrame%enable", bbWireFrame);
	rtSym("AmbientLight#red#green#blue", bbAmbientLight);
	rtSym("ClearCollisions", bbClearCollisions);
	rtSym("Collisions%source_type%destination_type%method%response", bbCollisions);
	rtSym("UpdateWorld#elapsed_time=1", bbUpdateWorld);
	rtSym("CaptureWorld", bbCaptureWorld);
	rtSym("RenderWorld#tween=1", bbRenderWorld);
	rtSym("ClearWorld%entities=1%brushes=1%textures=1%effects=1", bbClearWorld);
	rtSym("PinEntity%entity", bbPinEntity);
	rtSym("UnpinEntity%entity", bbUnpinEntity);
	rtSym("PinTexture%texture", bbPinTexture);
	rtSym("UnpinTexture%texture", bbUnpinTexture);
	rtSym("PinBrush%brush", bbPinBrush);
	rtSym("UnpinBrush%brush", bbUnpinBrush);
	rtSym("RenderEntity%entity%camera#tween=1", bbRenderEntity);
	rtSym("%ActiveTextures", bbActiveTextures);
	rtSym("%TrisRendered", bbTrisRendered);
#ifdef USING_LAME_FEATURES
	rtSym("ScissorRect%enable%x=0%y=0%width=0%height=0", bbSetScissorRect);
	rtSym("TextureDivisor%div", bbSetTextureDivisor);
#endif
	rtSym("#Stats3D%type", bbStats3D);

	rtSym("%CreateTexture%width%height%flags=0%frames=1", bbCreateTexture);
	rtSym("%LoadTexture$file%flags=1", bbLoadTexture);
#ifdef USING_LAME_FEATURES
	rtSym("SetTextureLoadPathMutator%handler", bbSetTextureLoadPathMutator);
#endif
	rtSym("%LoadAnimTexture$file%flags%width%height%first%count", bbLoadAnimTexture);
	rtSym("FreeTexture%texture", bbFreeTexture);
#ifdef USING_LAME_FEATURES
	rtSym("%GetTexture%id", bbGetTexture);
	rtSym("%GetTexturesCount", bbGetTexturesCount);
#endif
	rtSym("TextureBlend%texture%blend", bbTextureBlend);
	rtSym("TextureCoords%texture%coords", bbTextureCoords);
	rtSym("TextureBumpEnvMat%texture%x%y#envmat", bbTextureBumpEnvMat);
	rtSym("TextureBumpEnvScale%texture#envmat", bbTextureBumpEnvScale);
	rtSym("TextureBumpEnvOffset%texture#envoffset", bbTextureBumpEnvOffset);

	rtSym("%LoadEffect$filename", bbLoadEffect);
	rtSym("FreeEffect%effect", bbFreeEffect);
	rtSym("SetEntityEffect%entity%effect", bbSetEntityEffect);
	rtSym("SetBrushEffect%brush%effect", bbSetBrushEffect);
	rtSym("SetEffectFloat%effect$name#value", bbSetEffectFloat);
	rtSym("EffectBool%effect$name%value", bbEffectBool);
	rtSym("EffectInt%effect$name%value", bbEffectInt);
	rtSym("SetEffectVector%effect$name#x#y#z#w", bbSetEffectVector);
	rtSym("SetEffectMatrix%effect$name#m11#m12#m13#m14#m21#m22#m23#m24#m31#m32#m33#m34#m41#m42#m43#m44", bbSetEffectMatrix);
	rtSym("SetEffectTexture%effect$name%texture", bbSetEffectTexture);

	rtSym("%LoadShader$filename", bbLoadEffect);
	rtSym("FreeShader%shader", bbFreeEffect);
	rtSym("SetEntityShader%entity%shader", bbSetEntityEffect);
	rtSym("SetBrushShader%brush%shader", bbSetBrushEffect);
	rtSym("SetShaderFloat%shader$name#value", bbSetEffectFloat);
	rtSym("SetShaderVector%shader$name#x#y#z#w", bbSetEffectVector);
	rtSym("SetShaderMatrix%shader$name#m11#m12#m13#m14#m21#m22#m23#m24#m31#m32#m33#m34#m41#m42#m43#m44", bbSetEffectMatrix);
	rtSym("SetShaderTexture%shader$name%texture", bbSetEffectTexture);

	rtSym("ScaleTexture%texture#u_scale#v_scale", bbScaleTexture);
	rtSym("RotateTexture%texture#angle", bbRotateTexture);
	rtSym("PositionTexture%texture#u_offset#v_offset", bbPositionTexture);
	rtSym("TextureLodBias#bias", bbTextureLodBias);
	rtSym("TextureAnisotropic%level", bbTextureAnisotropic);
	rtSym("BumpNormalize%enable", bbBumpNormalize);

	rtSym("%TextureWidth%texture", bbTextureWidth);
	rtSym("%TextureHeight%texture", bbTextureHeight);
	rtSym("$TextureName%texture", bbTextureName);
	rtSym("SetCubeFace%texture%face", bbSetCubeFace);
	rtSym("SetCubeMode%texture%mode", bbSetCubeMode);
	rtSym("%TextureBuffer%texture%frame=0", bbTextureBuffer);
	rtSym("ClearTextureFilters", bbClearTextureFilters);
	rtSym("TextureFilter$match_text%texture_flags=0", bbTextureFilter);

	rtSym("%CreateBrush#red=255#green=255#blue=255", bbCreateBrush);
	rtSym("%LoadBrush$file%texture_flags=1#u_scale=1#v_scale=1", bbLoadBrush);
	rtSym("FreeBrush%brush", bbFreeBrush);
#ifdef USING_LAME_FEATURES
	rtSym("%GetBrush%id", bbGetBrush);
	rtSym("%GetBrushesCount", bbGetBrushesCount);
#endif
	rtSym("BrushColor%brush#red#green#blue", bbBrushColor);
	rtSym("BrushAlpha%brush#alpha", bbBrushAlpha);
	rtSym("BrushShininess%brush#shininess", bbBrushShininess);
#ifdef USING_LAME_FEATURES
	rtSym("BrushMaterial%brush#roughness#metallic", bbBrushMaterial);
#endif
	rtSym("BrushTexture%brush%texture%frame=0%index=0", bbBrushTexture);
	rtSym("%GetBrushTexture%brush%index=0", bbGetBrushTexture);
#ifdef USING_LAME_FEATURES
	rtSym("%GetEntityTexture%entity%index", bbGetEntityTexture);
	rtSym("%GetEntityTextureBuffer%entity%index%frame=0", bbGetEntityTextureBuffer);
#endif
	rtSym("BrushBlend%brush%blend", bbBrushBlend);
#ifdef USING_LAME_FEATURES
	rtSym("%GetBrushBlend%brush", bbGetBrushBlend);
#endif
	rtSym("BrushFX%brush%fx", bbBrushFX);

	rtSym("%LoadMesh$file%parent=0", bbLoadMesh);
	rtSym("%LoadAnimMesh$file%parent=0", bbLoadAnimMesh);
	rtSym("%LoadAnimSeq%entity$file", bbLoadAnimSeq);

	rtSym("%CreateMesh%parent=0", bbCreateMesh);
	rtSym("%CreateCube%parent=0", bbCreateCube);
	rtSym("%CreateSphere%segments=8%parent=0", bbCreateSphere);
	rtSym("%CreateCylinder%segments=8%solid=1%parent=0", bbCreateCylinder);
	rtSym("%CreateCone%segments=8%solid=1%parent=0", bbCreateCone);
	rtSym("%CopyMesh%mesh%parent=0", bbCopyMesh);
	rtSym("ScaleMesh%mesh#x_scale#y_scale#z_scale", bbScaleMesh);
	rtSym("RotateMesh%mesh#pitch#yaw#roll", bbRotateMesh);
	rtSym("PositionMesh%mesh#x#y#z", bbPositionMesh);
	rtSym("FitMesh%mesh#x#y#z#width#height#depth%uniform=0", bbFitMesh);
	rtSym("FlipMesh%mesh", bbFlipMesh);
	rtSym("PaintMesh%mesh%brush", bbPaintMesh);
	rtSym("AddMesh%source_mesh%dest_mesh", bbAddMesh);
	rtSym("UpdateNormals%mesh", bbUpdateNormals);
	rtSym("LightMesh%mesh#red#green#blue#range=0#x=0#y=0#z=0", bbLightMesh);
	rtSym("#MeshWidth%mesh", bbMeshWidth);
	rtSym("#MeshHeight%mesh", bbMeshHeight);
	rtSym("#MeshDepth%mesh", bbMeshDepth);
	rtSym("%MeshesIntersect%mesh_a%mesh_b", bbMeshesIntersect);
	rtSym("%CountSurfaces%mesh", bbCountSurfaces);
	rtSym("%GetSurface%mesh%surface_index", bbGetSurface);
	rtSym("MeshCullBox%mesh#x#y#z#width#height#depth", bbMeshCullBox);
#ifdef USING_LAME_FEATURES
	rtSym("GetMeshBox%mesh%x%y%z%width%height%depth", bbGetMeshBox);
#endif

	rtSym("%CreateSurface%mesh%brush=0", bbCreateSurface);
	rtSym("%GetSurfaceBrush%surface", bbGetSurfaceBrush);
	rtSym("%GetEntityBrush%entity", bbGetEntityBrush);
	rtSym("%FindSurface%mesh%brush", bbFindSurface);
	rtSym("ClearSurface%surface%clear_vertices=1%clear_triangles=1", bbClearSurface);
	rtSym("PaintSurface%surface%brush", bbPaintSurface);
	rtSym("%AddVertex%surface#x#y#z#u=0#v=0#w=1", bbAddVertex);
	rtSym("%AddTriangle%surface%v0%v1%v2", bbAddTriangle);
	rtSym("ParticleBasis#xx#xy#xz#yx#yy#yz", bbParticleBasis);
	rtSym("AddParticle%surface#x#y#z#sx#sy#angle#red#green#blue#alpha=1", bbAddParticle);
	rtSym("VertexCoords%surface%index#x#y#z", bbVertexCoords);
	rtSym("VertexNormal%surface%index#nx#ny#nz", bbVertexNormal);
	rtSym("VertexColor%surface%index#red#green#blue#alpha=1", bbVertexColor);
	rtSym("VertexTexCoords%surface%index#u#v#w=1%coord_set=0", bbVertexTexCoords);
	rtSym("%CountVertices%surface", bbCountVertices);
	rtSym("%CountTriangles%surface", bbCountTriangles);
	rtSym("#VertexX%surface%index", bbVertexX);
	rtSym("#VertexY%surface%index", bbVertexY);
	rtSym("#VertexZ%surface%index", bbVertexZ);
	rtSym("#VertexNX%surface%index", bbVertexNX);
	rtSym("#VertexNY%surface%index", bbVertexNY);
	rtSym("#VertexNZ%surface%index", bbVertexNZ);
	rtSym("#VertexRed%surface%index", bbVertexRed);
	rtSym("#VertexGreen%surface%index", bbVertexGreen);
	rtSym("#VertexBlue%surface%index", bbVertexBlue);
	rtSym("#VertexAlpha%surface%index", bbVertexAlpha);
	rtSym("#VertexU%surface%index%coord_set=0", bbVertexU);
	rtSym("#VertexV%surface%index%coord_set=0", bbVertexV);
	rtSym("#VertexW%surface%index%coord_set=0", bbVertexW);
	rtSym("%TriangleVertex%surface%index%vertex", bbTriangleVertex);

	rtSym("%CreateCamera%parent=0", bbCreateCamera);
	rtSym("CameraZoom%camera#zoom", bbCameraZoom);
	rtSym("CameraRange%camera#near#far", bbCameraRange);
	rtSym("#GetCameraRangeNear%camera", bbGetCameraRangeNear);
	rtSym("#GetCameraRangeFar%camera", bbGetCameraRangeFar);
	rtSym("CameraClsColor%camera#red#green#blue#alpha=1", bbCameraClsColor);
	rtSym("CameraClsMode%camera%cls_color%cls_zbuffer", bbCameraClsMode);
	rtSym("CameraProjMode%camera%mode", bbCameraProjMode);
	rtSym("CameraViewport%camera%x%y%width%height", bbCameraViewport);
	rtSym("CameraFogColor%camera#red#green#blue", bbCameraFogColor);
	rtSym("CameraFogRange%camera#near#far", bbCameraFogRange);
	rtSym("#GetCameraFogRangeNear%camera", bbGetCameraFogRangeNear);
	rtSym("#GetCameraFogRangeFar%camera", bbGetCameraFogRangeFar);
	rtSym("CameraFogDensity%camera#density", bbCameraFogDensity);
	rtSym("CameraFogMode%camera%mode", bbCameraFogMode);
#ifdef USING_LAME_FEATURES
	rtSym("CameraCullMode%camera%mode", bbCameraCullMode);
	rtSym("CameraDepthBias%camera#bias#slope", bbCameraDepthBias);
	rtSym("CameraReverseZ%camera%enable", bbCameraReverseZ);
	rtSym("CameraColorWrite%camera%enable", bbCameraColorWrite);
	rtSym("%CameraMatrix%camera%typ%tween=1", bbCameraMatrix);
#endif
	rtSym("CameraProject%camera#x#y#z", bbCameraProject);
	rtSym("#ProjectedX", bbProjectedX);
	rtSym("#ProjectedY", bbProjectedY);
	rtSym("#ProjectedZ", bbProjectedZ);

	rtSym("%EntityInView%entity%camera", bbEntityInView);
	rtSym("%EntityVisible%src_entity%dest_entity", bbEntityVisible);

	rtSym("%EntityPick%entity#range", bbEntityPick);
	rtSym("%LinePick#x#y#z#dx#dy#dz#radius=0", bbLinePick);
	rtSym("%CameraPick%camera#viewport_x#viewport_y", bbCameraPick);

	rtSym("#PickedX", bbPickedX);
	rtSym("#PickedY", bbPickedY);
	rtSym("#PickedZ", bbPickedZ);
	rtSym("#PickedNX", bbPickedNX);
	rtSym("#PickedNY", bbPickedNY);
	rtSym("#PickedNZ", bbPickedNZ);
	rtSym("#PickedTime", bbPickedTime);
	rtSym("%PickedEntity", bbPickedEntity);
	rtSym("%PickedSurface", bbPickedSurface);
	rtSym("%PickedTriangle", bbPickedTriangle);

	rtSym("%CreateLight%type=1%parent=0", bbCreateLight);
	rtSym("LightColor%light#red#green#blue", bbLightColor);
	rtSym("LightRange%light#range", bbLightRange);
#ifdef USING_LAME_FEATURES
	rtSym("#GetLightRange%light", bbGetLightRange);
#endif
	rtSym("LightConeAngles%light#inner_angle#outer_angle", bbLightConeAngles);

	rtSym("%CreatePivot%parent=0", bbCreatePivot);

	rtSym("%CreateSprite%parent=0", bbCreateSprite);
	rtSym("%LoadSprite$file%texture_flags=1%parent=0", bbLoadSprite);
	rtSym("RotateSprite%sprite#angle", bbRotateSprite);
	rtSym("ScaleSprite%sprite#x_scale#y_scale", bbScaleSprite);
	rtSym("HandleSprite%sprite#x_handle#y_handle", bbHandleSprite);
	rtSym("SpriteViewMode%sprite%view_mode", bbSpriteViewMode);

	rtSym("%LoadMD2$file%parent=0", bbLoadMD2);
	rtSym("AnimateMD2%md2%mode=1#speed=1%first_frame=0%last_frame=9999#transition=0", bbAnimateMD2);
	rtSym("#MD2AnimTime%md2", bbMD2AnimTime);
	rtSym("%MD2AnimLength%md2", bbMD2AnimLength);
	rtSym("%MD2Animating%md2", bbMD2Animating);

	rtSym("%LoadBSP$file#gamma_adj=0%parent=0", bbLoadBSP);
	rtSym("BSPLighting%bsp%use_lightmaps", bbBSPLighting);
	rtSym("BSPAmbientLight%bsp#red#green#blue", bbBSPAmbientLight);

	rtSym("%CreateMirror%parent=0", bbCreateMirror);

	rtSym("%CreatePlane%segments=1%parent=0", bbCreatePlane);

	rtSym("%CreateDecal%texture=0%parent=0", bbCreateDecal);
	rtSym("ProjectDecal%decal%source", bbProjectDecal);
	rtSym("ClearDecal%decal", bbClearDecal);

	rtSym("%CreateTerrain%grid_size%parent=0", bbCreateTerrain);
	rtSym("%LoadTerrain$heightmap_file%parent=0", bbLoadTerrain);
	rtSym("TerrainDetail%terrain%detail_level%morph=0", bbTerrainDetail);
	rtSym("TerrainShading%terrain%enable", bbTerrainShading);
	rtSym("#TerrainX%terrain#world_x#world_y#world_z", bbTerrainX);
	rtSym("#TerrainY%terrain#world_x#world_y#world_z", bbTerrainY);
	rtSym("#TerrainZ%terrain#world_x#world_y#world_z", bbTerrainZ);
	rtSym("%TerrainSize%terrain", bbTerrainSize);
	rtSym("#TerrainHeight%terrain%terrain_x%terrain_z", bbTerrainHeight);
	rtSym("ModifyTerrain%terrain%terrain_x%terrain_z#height%realtime=0", bbModifyTerrain);

	rtSym("%CreateListener%parent#rolloff_factor=1#doppler_scale=1#distance_scale=1", bbCreateListener);
	rtSym("%EmitSound%sound%entity", bbEmitSound);

	rtSym("%CopyEntity%entity%parent=0", bbCopyEntity);

	rtSym("#EntityX%entity%global=0", bbEntityX);
	rtSym("#EntityY%entity%global=0", bbEntityY);
	rtSym("#EntityZ%entity%global=0", bbEntityZ);
	rtSym("#EntityPitch%entity%global=0", bbEntityPitch);
	rtSym("#EntityYaw%entity%global=0", bbEntityYaw);
	rtSym("#EntityRoll%entity%global=0", bbEntityRoll);
	rtSym("#EntityScaleX%entity%global=0", bbEntityScaleX);
	rtSym("#EntityScaleY%entity%global=0", bbEntityScaleY);
	rtSym("#EntityScaleZ%entity%global=0", bbEntityScaleZ);
	rtSym("#GetMatElement%entity%row%column", bbGetMatElement);
	rtSym("TFormPoint#x#y#z%source_entity%dest_entity", bbTFormPoint);
	rtSym("TFormVector#x#y#z%source_entity%dest_entity", bbTFormVector);
	rtSym("TFormNormal#x#y#z%source_entity%dest_entity", bbTFormNormal);
	rtSym("#TFormedX", bbTFormedX);
	rtSym("#TFormedY", bbTFormedY);
	rtSym("#TFormedZ", bbTFormedZ);
	rtSym("#VectorYaw#x#y#z", bbVectorYaw);
	rtSym("#VectorPitch#x#y#z", bbVectorPitch);
	rtSym("#DeltaPitch%src_entity%dest_entity", bbDeltaPitch);
	rtSym("#DeltaYaw%src_entity%dest_entity", bbDeltaYaw);

	rtSym("ResetEntity%entity", bbResetEntity);
	rtSym("EntityType%entity%collision_type%recursive=0", bbEntityType);
	rtSym("EntityPickMode%entity%pick_geometry%obscurer=1", bbEntityPickMode);
#ifdef USING_LAME_FEATURES
	rtSym("GetEntityPickMode%entity%pick_geometry%obscurer", bbGetEntityPickMode);
#endif
	rtSym("%GetParent%entity", bbGetParent);
	rtSym("%GetEntityType%entity", bbGetEntityType);
#ifdef USING_LAME_FEATURES
	rtSym("MaskEntity%entity%mask", bbMaskEntity);
	rtSym("%EntityMask%entity", bbEntityMask);
#endif
	rtSym("EntityRadius%entity#x_radius#y_radius=0", bbEntityRadius);
	rtSym("EntityBox%entity#x#y#z#width#height#depth", bbEntityBox);
#ifdef USING_LAME_FEATURES
	rtSym("GetEntityBox%entity%x%y%z%width%height%depth", bbGetEntityBox);
#endif
	rtSym("#EntityDistance%source_entity%destination_entity", bbEntityDistance);
	rtSym("#EntityDistanceSquared%source_entity%destination_entity", bbEntityDistanceSquared);
	rtSym("%EntityCollided%entity%type", bbEntityCollided);

	rtSym("%CountCollisions%entity", bbCountCollisions);
	rtSym("#CollisionX%entity%collision_index", bbCollisionX);
	rtSym("#CollisionY%entity%collision_index", bbCollisionY);
	rtSym("#CollisionZ%entity%collision_index", bbCollisionZ);
	rtSym("#CollisionNX%entity%collision_index", bbCollisionNX);
	rtSym("#CollisionNY%entity%collision_index", bbCollisionNY);
	rtSym("#CollisionNZ%entity%collision_index", bbCollisionNZ);
	rtSym("#CollisionTime%entity%collision_index", bbCollisionTime);
	rtSym("%CollisionEntity%entity%collision_index", bbCollisionEntity);
	rtSym("%CollisionSurface%entity%collision_index", bbCollisionSurface);
	rtSym("%CollisionTriangle%entity%collision_index", bbCollisionTriangle);

	rtSym("#Distance#x1#x2#y1#y2#z1=0#z2=0", bbDistance);
	rtSym("#DistanceSquared#x1#x2#y1#y2#z1=0#z2=0", bbDistanceSquared);

	rtSym("MoveEntity%entity#x#y#z", bbMoveEntity);
	rtSym("TurnEntity%entity#pitch#yaw#roll%global=0", bbTurnEntity);
	rtSym("TranslateEntity%entity#x#y#z%global=0", bbTranslateEntity);
	rtSym("PositionEntity%entity#x#y#z%global=0", bbPositionEntity);
	rtSym("ScaleEntity%entity#x_scale#y_scale#z_scale%global=0", bbScaleEntity);
	rtSym("RotateEntity%entity#pitch#yaw#roll%global=0", bbRotateEntity);
	rtSym("PointEntity%entity%target#roll=0", bbPointEntity);
	rtSym("AlignToVector%entity#vector_x#vector_y#vector_z%axis#rate=1", bbAlignToVector);
	rtSym("SetAnimTime%entity#time%anim_seq=0", bbSetAnimTime);
	rtSym("Animate%entity%mode=1#speed=1%sequence=0#transition=0", bbAnimate);
	rtSym("SetAnimKey%entity%frame%pos_key=1%rot_key=1%scale_key=1", bbSetAnimKey);
	rtSym("%AddAnimSeq%entity%length", bbAddAnimSeq);
	rtSym("%ExtractAnimSeq%entity%first_frame%last_frame%anim_seq=0", bbExtractAnimSeq);
	rtSym("%AnimSeq%entity", bbAnimSeq);
	rtSym("#AnimTime%entity", bbAnimTime);
	rtSym("%AnimLength%entity", bbAnimLength);
	rtSym("%Animating%entity", bbAnimating);
	rtSym("%BlendAnim%entity%sequence#weight=1%mode=1#speed=1#fade=0%additive=0%ref=-1", bbBlendAnim);
	rtSym("StopAnimBlend%entity%sequence", bbStopAnimBlend);
	rtSym("#AnimBlendWeight%entity%sequence", bbAnimBlendWeight);
	rtSym("%CountAnimBlends%entity", bbCountAnimBlends);

	rtSym("EntityParent%entity%parent%global=1", bbEntityParent);
	rtSym("%CountChildren%entity", bbCountChildren);
	rtSym("%GetChild%entity%index", bbGetChild);
	rtSym("%FindChild%entity$name", bbFindChild);
#ifdef USING_LAME_FEATURES
	rtSym("%FindMesh$file", bbFindMesh);
#endif

	rtSym("PaintEntity%entity%brush", bbPaintEntity);
	rtSym("EntityColor%entity#red#green#blue", bbEntityColor);
	rtSym("EntityAlpha%entity#alpha", bbEntityAlpha);
	rtSym("EntityShininess%entity#shininess", bbEntityShininess);
#ifdef USING_LAME_FEATURES
	rtSym("EntityMaterial%entity#roughness#metallic", bbEntityMaterial);
#endif
	rtSym("EntityTexture%entity%texture%frame=0%index=0", bbEntityTexture);
	rtSym("EntityBlend%entity%blend", bbEntityBlend);
#ifdef USING_LAME_FEATURES
	rtSym("%EntityColorR%entity", bbEntityColorR);
	rtSym("%EntityColorG%entity", bbEntityColorG);
	rtSym("%EntityColorB%entity", bbEntityColorB);
	rtSym("#GetEntityAlpha%entity", bbGetEntityAlpha);
	rtSym("%GetEntityBlend%entity", bbGetEntityBlend);
#endif
	rtSym("EntityFX%entity%fx", bbEntityFX);
	rtSym("%EntityInstancing%entity%enable", bbEntityInstancing);
	rtSym("EntityAutoFade%entity#near#far", bbEntityAutoFade);
	rtSym("EntityOrder%entity%order", bbEntityOrder);
	rtSym("HideEntity%entity", bbHideEntity);
	rtSym("ShowEntity%entity", bbShowEntity);
	rtSym("%EntityHidden%entity", bbEntityHidden);
	rtSym("FreeEntity%entity", bbFreeEntity);
	rtSym("%EntityExist%entity", bbEntityExist);

	rtSym("NameEntity%entity$name", bbNameEntity);
	rtSym("$EntityName%entity", bbEntityName);
#ifdef USING_LAME_FEATURES
	rtSym("$EntityFilename%entity", bbEntityFilename);
#endif
	rtSym("$EntityClass%entity", bbEntityClass);

	rtSym("%MemoryLoad", bbMemoryLoad);
	rtSym("%TotalPhys", bbTotalPhys);
	rtSym("%AvailPhys", bbAvailPhys);
	rtSym("%TotalVirtual", bbTotalVirtual);
	rtSym("%AvailVirtual", bbAvailVirtual);

	rtSym("%RunningOnWine", bbRunningUnderWine);

	rtSym("%CreateScene", bbCreateScene);
	rtSym("SetScene%scene_id", bbSetScene);
	rtSym("ClearScene%scene_id", bbClearScene);
	rtSym("%GetCurrentScene", bbGetCurrentScene);
	rtSym("%SceneExists%scene_id", bbSceneExists);
}