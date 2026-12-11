#include "std.h"
#include "loader_b3d.h"
#include "meshmodel.h"
#include "pivot.h"
#include "meshutil.h"


static thread_local FILE* in;
static thread_local long file_end;
static thread_local std::vector<int> chunk_stack;
static thread_local std::vector<Texture> textures;
static thread_local std::vector<Brush> brushes;
static thread_local std::vector<Object*> bones;

static thread_local bool collapse;
static thread_local bool animonly;

static int swap_endian(int n) {
	return ((n & 0xff) << 24) | ((n & 0xff00) << 8) | ((n & 0xff0000) >> 8) | ((n & 0xff000000) >> 24);
}

static void clear() {
	bones.clear();
	brushes.clear();
	textures.clear();
	chunk_stack.clear();
}

static int readChunk() {
	int header[2];
	if (fread(header, 8, 1, in) < 1) {
		chunk_stack.push_back((int)ftell(in));
		return 0;
	}
	long pos = ftell(in);
	long size = header[1];
	long avail = file_end > pos ? file_end - pos : 0;
	if (size < 0) size = 0;
	if (size > avail) size = avail;
	chunk_stack.push_back((int)(pos + size));
	return swap_endian(header[0]);
}

static void exitChunk() {
	fseek(in, chunk_stack.back(), SEEK_SET);
	chunk_stack.pop_back();
}

static int chunkSize() {
	if (chunk_stack.empty()) return 0;
	long n = chunk_stack.back() - ftell(in);
	return n > 0 ? n : 0;
}

static void read(void* buf, int n) {
	size_t got = fread(buf, 1, n, in);
	if (got < (size_t)n) memset((char*)buf + got, 0, n - got);
}

static void skip(int n) {
	fseek(in, n, SEEK_CUR);
}

static int readInt() {
	int n;
	read(&n, 4);
	return n;
}

static void readIntArray(int t[], int n) {
	read(t, n * 4);
}

static float readFloat() {
	float n;
	read(&n, 4);
	return n;
}

static void readFloatArray(float t[], int n) {
	read(t, n * 4);
}

static void readColor(unsigned* t) {
	float r = readFloat(); if (r < 0) r = 0; else if (r > 1) r = 1;
	float g = readFloat(); if (g < 0) g = 0; else if (g > 1) g = 1;
	float b = readFloat(); if (b < 0) b = 0; else if (b > 1) b = 1;
	float a = readFloat(); if (a < 0) a = 0; else if (a > 1) a = 1;
	*t = (int(a * 255) << 24) | (int(r * 255) << 16) | (int(g * 255) << 8) | int(b * 255);
}

static std::string readString() {
	std::string t;
	for (;;) {
		char c;
		if (fread(&c, 1, 1, in) != 1) return t;
		if (!c) return t;
		t += c;
		if (t.size() > 65535) return t;
	}
}

static void readTextures() {
	while (chunkSize()) {
		std::string name = readString();
		int flags = readInt();
		int blend = readInt();
		float pos[2], scl[2];
		readFloatArray(pos, 2);
		readFloatArray(scl, 2);
		float rot = readFloat();

		//create texture
		Texture tex(name, flags & 0xffff);

		tex.setBlend(blend);
		if (flags & 0x10000) tex.setFlags(sdlScene::TEX_COORDS2);

		if (pos[0] != 0 || pos[1] != 0) tex.setPosition(pos[0], pos[1]);
		if (scl[0] != 1 || scl[1] != 1) tex.setScale(scl[0], scl[1]);
		if (rot != 0) tex.setRotation(rot);

		textures.push_back(tex);
	}
}

static void readBrushes() {
	int n_texs = readInt();

	while (chunkSize()) {
		std::string name = readString();
		float col[4];
		readFloatArray(col, 4);
		float shi = readFloat();
		int blend = readInt();
		int fx = readInt();
		int tex_id[8] = { -1,-1,-1,-1,-1,-1,-1,-1 };
		readIntArray(tex_id, std::clamp(n_texs, 0, 8));

		Brush bru;

		bru.setColor(Vector(col[0], col[1], col[2]));
		bru.setAlpha(col[3]);
		bru.setShininess(shi);
		bru.setBlend(blend);
		bru.setFX(fx);

		for (int k = 0; k < 8; ++k) {
			if (tex_id[k] < 0 || tex_id[k] >= (int)textures.size()) continue;
			bru.setTexture(k, textures[tex_id[k]], 0);
		}

		brushes.push_back(bru);
	}
}

static int readVertices() {

	int flags = readInt();
	int tc_sets = readInt();
	int tc_size = readInt();

	if (tc_sets < 0) tc_sets = 0;
	else if (tc_sets > 8) tc_sets = 8;
	if (tc_size < 0) tc_size = 0;
	else if (tc_size > 4) tc_size = 4;

	int vertex_size = 3 * sizeof(float); // coords
	if (flags & 1) vertex_size += 3 * sizeof(float); // normal
	if (flags & 2) vertex_size += 4 * sizeof(float); // color
	vertex_size += (int)(tc_sets * (long long)tc_size * sizeof(float));

	int remaining = chunk_stack.back() - ftell(in);
	if (remaining <= 0) return flags;
	int num_vertices = remaining / vertex_size;

	char* buffer = new char[remaining];
	read(buffer, remaining);

	char* ptr = buffer;
	float tc[4] = { 0 };

	for (int i = 0; i < num_vertices; ++i) {
		Surface::Vertex t;

		// coords
		memcpy(t.coords, ptr, 12); ptr += 12;

		if (flags & 1) {
			memcpy(t.normal, ptr, 12); ptr += 12;
		}
		if (flags & 2) {
			float rgba[4];
			memcpy(rgba, ptr, 16); ptr += 16;
			float r = rgba[0]; if (r < 0) r = 0; else if (r > 1) r = 1;
			float g = rgba[1]; if (g < 0) g = 0; else if (g > 1) g = 1;
			float b = rgba[2]; if (b < 0) b = 0; else if (b > 1) b = 1;
			float a = rgba[3]; if (a < 0) a = 0; else if (a > 1) a = 1;
			t.color = (unsigned(a * 255) << 24) | (unsigned(r * 255) << 16) | (unsigned(g * 255) << 8) | unsigned(b * 255);
		}
		for (int k = 0; k < tc_sets; ++k) {
			int tc_copy = tc_size < 4 ? tc_size : 4;
			memcpy(tc, ptr, tc_copy * sizeof(float)); ptr += tc_size * sizeof(float);
			if (k < 2) memcpy(t.tex_coords[k], tc, 8);
		}
		MeshLoader::addVertex(t);
	}

	delete[] buffer;
	return flags;
}

static void readTriangles() {
	int brush_id = readInt();
	Brush b = brush_id >= 0 && brush_id < (int)brushes.size() ? brushes[brush_id] : Brush();
	while (chunkSize()) {
		int verts[3];
		readIntArray(verts, 3);
		MeshLoader::addTriangle(verts, b);
	}
}

static int readMesh() {
	int flags = 0;
	while (chunkSize()) {
		switch (readChunk()) {
		case 'VRTS':
			flags = readVertices();
			break;
		case 'TRIS':
			readTriangles();
			break;
		}
		exitChunk();
	}
	return flags;
}

static Object* readBone() {

#ifdef SHOW_BONES
	Brush b;
	b.setColor(Vector(1, 0, 0));
	b.setAlpha(.75f);
	MeshModel* bone = MeshUtil::createSphere(b, 16);
	Transform t;
	t.m.i.x = .1f;
	t.m.j.y = .1f;
	t.m.k.z = .1f;
	bone->transform(t);
#else
	Pivot* bone = new Pivot();
#endif

	bones.push_back(bone);

	while (chunkSize()) {
		int vert = readInt();
		float weight = readFloat();
		MeshLoader::addBone(vert, weight, bones.size());
	}
	return bone;
}

static void readKeys(Animation& anim) {
	int flags = readInt();
	while (chunkSize()) {
		int frame = readInt();
		if (flags & 1) {
			float pos[3];
			readFloatArray(pos, 3);
			anim.setPositionKey(frame, Vector(pos[0], pos[1], pos[2]));
		}
		if (flags & 2) {
			float scl[3];
			readFloatArray(scl, 3);
			anim.setScaleKey(frame, Vector(scl[0], scl[1], scl[2]));
		}
		if (flags & 4) {
			float rot[4];
			readFloatArray(rot, 4);
			anim.setRotationKey(frame, Quat(rot[0], Vector(rot[1], rot[2], rot[3])));
		}
	}
}

static Object* readObject(Object* parent) {

	Object* obj = 0;

	std::string name = readString();
	float pos[3], scl[3], rot[4];
	readFloatArray(pos, 3);
	readFloatArray(scl, 3);
	readFloatArray(rot, 4);

	Animation keys;
	int anim_len = 0;
	MeshModel* mesh = 0;
	int mesh_flags, mesh_brush;

	while (chunkSize()) {
		switch (readChunk()) {
		case 'MESH':
			MeshLoader::beginMesh();
			obj = mesh = new MeshModel();
			mesh_brush = readInt();
			mesh_flags = readMesh();
			break;
		case 'PIVO': //Fix for modern fragMOTION versions.
		case 'BONE':
			obj = readBone();
			break;
		case 'KEYS':
			readKeys(keys);
			break;
		case 'ANIM':
			readInt();
			anim_len = readInt();
			readFloat();
			break;
		case 'NODE':
			if (!obj) obj = new MeshModel();
			readObject(obj);
			break;
		}
		exitChunk();
	}

	if (!obj) obj = new MeshModel();

	obj->setName(name);
	obj->setLocalPosition(Vector(pos[0], pos[1], pos[2]));
	obj->setLocalScale(Vector(scl[0], scl[1], scl[2]));
	obj->setLocalRotation(Quat(rot[0], Vector(rot[1], rot[2], rot[3])));
	obj->setAnimation(keys);

	if (mesh) {
		MeshLoader::endMesh(mesh);
		if (!(mesh_flags & 1)) mesh->updateNormals();
		if (mesh_brush >= 0 && mesh_brush < (int)brushes.size()) mesh->setBrush(brushes[mesh_brush]);
	}

	if (mesh && bones.size()) {
		bones.insert(bones.begin(), mesh);
		mesh->setAnimator(new Animator(bones, anim_len));
		mesh->createBones();
		bones.clear();
	}
	else if (anim_len) {
		obj->setAnimator(new Animator(obj, anim_len));
	}

	if (parent) obj->setParent(parent);

	return obj;
}

MeshModel* Loader_B3D::load(const std::string& f, const Transform& conv, int hint) {

	collapse = !!(hint & MeshLoader::HINT_COLLAPSE);
	animonly = !!(hint & MeshLoader::HINT_ANIMONLY);

	in = fopen(f.c_str(), "rb");
	if (!in) return 0;

	fseek(in, 0, SEEK_END);
	file_end = ftell(in);
	fseek(in, 0, SEEK_SET);

	::clear();

	int tag = readChunk();
	if (tag != 'BB3D') {
		fclose(in);
		return 0;
	}

	int version = readInt();
	if (version > 1) {
		fclose(in);
		return 0;
	}

	Object* obj = 0;
	while (chunkSize()) {
		switch (readChunk()) {
		case 'TEXS':
			readTextures();
			break;
		case 'BRUS':
			readBrushes();
			break;
		case 'NODE':
			obj = readObject(0);
			break;
		}
		exitChunk();
	}
	fclose(in);

	::clear();

	return obj ? obj->getModel()->getMeshModel() : 0;
}