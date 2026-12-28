#include "std.h"
#include "meshmodel.h"
#include "meshcollider.h"
#include "world.h"

extern sdlGraphics* sdl_graphics;
extern sdlRuntime* sdl_runtime;

bool MeshModel::gpu_skinning_enabled = false;

struct MeshModel::Rep : public Surface::Monitor {

	int ref_cnt;
	mutable Box box, cullBox;
	mutable MeshCollider* collider;
	mutable int box_valid, coll_valid, norms_valid;

	SurfaceList surfaces;
	std::vector<Transform> bone_tforms;

	Rep() :
		ref_cnt(1), collider(0), box_valid(-1), coll_valid(-1), norms_valid(-1) {
		geom_changes = brush_changes = 0;
	}

	~Rep() {
		delete collider;
		for(int k = 0; k < surfaces.size(); ++k) delete surfaces[k];
	}

	Surface* createSurface(const Brush& b) {
		Surface* t = new Surface(this);
		surfaces.push_back(t);
		t->setBrush(b);
		return t;
	}

	Surface* findSurface(const Brush& b) {
		for(int k = 0; k < surfaces.size(); ++k) {
			Surface* s = surfaces[k];
			if(s->getBrush() < b || b < s->getBrush()) continue;
			return s;
		}
		return 0;
	}

	void paint(const Brush& b) {
		for(int k = 0; k < surfaces.size(); ++k) {
			Surface* s = surfaces[k];
			s->setBrush(b);
		}
	}

	void add(Rep* t) {
		if(cullBox.empty() && !t->cullBox.empty()) {
			setCullBox(t->cullBox);
		}
		for(int k = 0; k < t->surfaces.size(); ++k) {
			Surface* src = t->surfaces[k];
			Surface* dest = findSurface(src->getBrush());
			if(!dest) dest = createSurface(src->getBrush());
			int j;
			for(j = 0; j < src->numTriangles(); ++j) {
				Surface::Triangle t = src->getTriangle(j);
				t.verts[0] += dest->numVertices();
				t.verts[1] += dest->numVertices();
				t.verts[2] += dest->numVertices();
				dest->addTriangle(t);
			}
			for(j = 0; j < src->numVertices(); ++j) {
				dest->addVertex(src->getVertex(j));
			}
		}
	}

	void transform(const Transform& t) {
		Matrix co = t.m.cofactor();
		for(int k = 0; k < surfaces.size(); ++k) {
			Surface* s = surfaces[k];
			for(int j = 0; j < s->numVertices(); ++j) {
				const Vector& v = s->getVertex(j).coords;
				const Vector& n = s->getVertex(j).normal;
				s->setCoords(j, t * v);
				s->setNormal(j, co * n);
			}
		}
	}

	void flip() {
		for(int k = 0; k < surfaces.size(); ++k) {
			Surface* s = surfaces[k];
			int j;
			for(j = 0; j < s->numVertices(); ++j) {
				s->setNormal(j, -s->getVertex(j).normal);
			}
			for(j = 0; j < s->numTriangles(); ++j) {
				Surface::Triangle t = s->getTriangle(j);
				std::swap(t.verts[1], t.verts[2]);
				s->setTriangle(j, t);
			}
		}
	}

	void setCullBox(const Box& t) {
		cullBox = t;
	}

	void updateNormals() {
		if(norms_valid != geom_changes) {
			for(int k = 0; k < surfaces.size(); ++k) {
				Surface* s = surfaces[k];
				s->updateNormals();
			}
			norms_valid = geom_changes;
		}
	}

	const Box& getBox()const {
		if(box_valid != geom_changes) {
			box.clear();
			for(int k = 0; k < surfaces.size(); ++k) {
				Surface* s = surfaces[k];
				for(int j = 0; j < s->numVertices(); ++j) {
					box.update(s->getVertex(j).coords);
				}
			}
			box_valid = geom_changes;
		}
		return box;
	}

	const Box& getCullBox()const {
		return cullBox.empty() ? getBox() : cullBox;
	}

	MeshCollider* getCollider()const {
		if(coll_valid != geom_changes) {
			delete collider;
			std::vector<MeshCollider::Vertex> verts;
			std::vector<MeshCollider::Triangle> tris;
			for(int k = 0; k < surfaces.size(); ++k) {
				Surface* s = surfaces[k];
				int j;
				for(j = 0; j < s->numTriangles(); ++j) {
					MeshCollider::Triangle q;
					q.verts[0] = s->getTriangle(j).verts[0] + verts.size();
					q.verts[1] = s->getTriangle(j).verts[1] + verts.size();
					q.verts[2] = s->getTriangle(j).verts[2] + verts.size();
					q.surface = s;
					q.index = j;
					tris.push_back(q);
				}
				for(j = 0; j < s->numVertices(); ++j) {
					MeshCollider::Vertex q;
					q.coords = s->getVertex(j).coords;
					verts.push_back(q);
				}
			}
			collider = new MeshCollider(verts, tris);
			coll_valid = geom_changes;
		}
		return collider;
	}
};

MeshModel::MeshModel() :
	rep(new Rep()), brush_changes(0) {
}

MeshModel::MeshModel(const MeshModel& t) : Model(t),
rep(t.rep), brush_changes(rep->brush_changes - 1) {
	++rep->ref_cnt;
	surf_bones.resize(t.surf_bones.size());
	bone_objs = t.bone_objs;
}

MeshModel::~MeshModel() {
	if(!--rep->ref_cnt) delete rep;
}

void MeshModel::updateNormals() {
	rep->updateNormals();
}

bool MeshModel::supportsInstancing()const {
	if(!sdl_graphics || !sdl_graphics->ensureInstancingShader()) return false;
	if(getRenderSpace() != RENDER_SPACE_LOCAL) return false;
	if(!surf_bones.empty()) return false;
	if(getEffect() || getBrush().getEffect()) return false;
	if(rep->surfaces.empty()) return false;

	for(int k = 0; k < rep->surfaces.size(); ++k) {
		Surface* s = rep->surfaces[k];
		Brush b(s->getBrush(), render_brush);
		if(!brushSupportsInstancing(b)) return false;
	}
	return true;
}

void MeshModel::setCullBox(const Box& box) {
	rep->setCullBox(box);
}

void MeshModel::setRenderBrush(const Brush& b) {
	--brush_changes;
	render_brush = b;
}

void MeshModel::createBones() {
	const std::vector<Object*>& bones = getAnimator()->getObjects();
	createBones(bones);
}

void MeshModel::createBones(const std::vector<Object*>& bones) {
	setRenderSpace(RENDER_SPACE_WORLD);
	bone_objs = bones;

	surf_bones.resize(bones.size());

	rep->bone_tforms.resize(bones.size());

	for(int k = 0; k < bones.size(); ++k) {
		rep->bone_tforms[k] = -bones[k]->getWorldTform();
	}
}

bool MeshModel::wantGpuSkinning() {
	if (!gpu_skinning_enabled) return false;
	if (!sdl_graphics) return false;
	if (!sdl_graphics->skinningSupported()) return false;
	if (!sdl_graphics->getSkinningShader()) return false;
	if ((int)surf_bones.size() > sdlMesh::MAX_SKIN_BONES) {
		if (!warned_bone_overflow) {
			std::string msg = "GPU skinning: mesh has " + std::to_string((int)surf_bones.size()) + " bones (max " + std::to_string((int)sdlMesh::MAX_SKIN_BONES) + "), falling back to CPU skinning";
			sdl_runtime->debugLog(msg.c_str());
			warned_bone_overflow = true;
		}
		return false;
	}
	return true;
}

void MeshModel::packBones(std::vector<float>& out)const {
	out.resize(surf_bones.size() * 12);
	for (int k = 0; k < surf_bones.size(); ++k) {
		const Transform& t = surf_bones[k].coord_tform;
		float* col = &out[k * 12];
		col[0] = t.m.i.x; col[1] = t.m.j.x; col[2] = t.m.k.x; col[3] = t.v.x;
		col[4] = t.m.i.y; col[5] = t.m.j.y; col[6] = t.m.k.y; col[7] = t.v.y;
		col[8] = t.m.i.z; col[9] = t.m.j.z; col[10] = t.m.k.z; col[11] = t.v.z;
	}
}

bool MeshModel::render(const RenderContext& rc) {

	const Box& b = rep->getCullBox();
	if(b.empty()) return false;

	if(!rc.getWorldFrustum().cull(getRenderTform() * b)) return false;

	if(brush_changes != rep->brush_changes) {
		brushes.clear();
		for(int k = 0; k < rep->surfaces.size(); ++k) {
			Surface* s = rep->surfaces[k];
			brushes.push_back(Brush(s->getBrush(), render_brush));
		}
		brush_changes = rep->brush_changes;
	}

	if(!surf_bones.size()) {
		for(int k = 0; k < rep->surfaces.size(); ++k) {
			Surface* s = rep->surfaces[k];
			if(sdlMesh* mesh = s->getMesh()) {
				enqueue(mesh, 0, s->numVertices(), 0, s->numTriangles(), brushes[k]);
			}
		}
		return false;
	}

	//OK, its boned!
	const std::vector<Object*>& bones = getAnimator() ? getAnimator()->getObjects() : bone_objs;

	int k;
	for(k = 0; k < bones.size(); ++k) {
		Transform t =
			bones[k]->getRenderTform() * rep->bone_tforms[k];
		surf_bones[k].coord_tform = t;
		surf_bones[k].normal_tform = t.m.cofactor();
	}

	bool use_gpu = wantGpuSkinning();
	std::vector<float> packed_bones;
	if (use_gpu) packBones(packed_bones);

	bool trans = false;
	for(k = 0; k < rep->surfaces.size(); ++k) {
		Surface* s = rep->surfaces[k];
		if(brushes[k].getBlend() == sdlScene::BLEND_REPLACE) {
			if (use_gpu) {
				if (sdlMesh* mesh = s->getSkinMesh()) {
					enqueueSkinned(mesh, 0, s->numVertices(), 0, s->numTriangles(), brushes[k], packed_bones.data(), (int)surf_bones.size());
					continue;
				}
			}
			if(sdlMesh* mesh = s->getMesh(surf_bones)) {
				enqueue(mesh, 0, s->numVertices(), 0, s->numTriangles(), brushes[k], false);
			}
		}
		else {
			trans = true;
		}
	}
	return trans;
}

void MeshModel::renderQueue(int type) {
	if(type == QUEUE_TRANSPARENT && surf_bones.size()) {
		bool use_gpu = wantGpuSkinning();
		std::vector<float> packed_bones;
		if (use_gpu) packBones(packed_bones);

		for(int k = 0; k < rep->surfaces.size(); ++k) {
			Surface* s = rep->surfaces[k];
			if(brushes[k].getBlend() != sdlScene::BLEND_REPLACE) {
				if (use_gpu) {
					if (sdlMesh* mesh = s->getSkinMesh()) {
						enqueueSkinned(mesh, 0, s->numVertices(), 0, s->numTriangles(), brushes[k], packed_bones.data(), (int)surf_bones.size());
						continue;
					}
				}
				if(sdlMesh* mesh = s->getMesh(surf_bones)) {
					enqueue(mesh, 0, s->numVertices(), 0, s->numTriangles(), brushes[k], false);
				}
			}
		}
	}
	Model::renderQueue(type);
}

Surface* MeshModel::createSurface(const Brush& b) {
	return rep->createSurface(b);
}

void MeshModel::flipTriangles() {
	rep->flip();
}

void MeshModel::transform(const Transform& t) {
	rep->transform(t);
}

void MeshModel::add(const MeshModel& t) {
	rep->add(t.rep);
}

void MeshModel::adopt(MeshModel& other) {
	Model::adopt(other);
	std::swap(rep, other.rep);
	surf_bones.swap(other.surf_bones);
	brushes.clear();
	brush_changes = -1;
}

const MeshModel::SurfaceList& MeshModel::getSurfaces()const {
	return rep->surfaces;
}

void MeshModel::paint(const Brush& b) {
	rep->paint(b);
}

const Box& MeshModel::getBox()const {
	return rep->getBox();
}

MeshCollider* MeshModel::getCollider()const {
	return rep->getCollider();
}

Surface* MeshModel::findSurface(const Brush& b)const {
	return rep->findSurface(b);
}

Box MeshModel::getWorldBounds() const {
	MeshCollider* c = getCollider();
	if (!c) return Box();
	return getWorldTform() * c->getBox();
}

bool MeshModel::collide(const Line& line, float radius, Collision* curr_coll, const Transform& t) {
	const Box& b = rep->getBox();
	if (!b.empty()) {
		Box wb = t * b;
		if (radius > 0) wb.expand(radius);
		if (!wb.overlaps(Box(line))) return false;
	}
	return getCollider()->collide(line, radius, curr_coll, t);
}

bool MeshModel::intersects(const MeshModel& m)const {
	return getCollider()->intersects(*m.getCollider(), -m.getWorldTform() * getWorldTform());
}