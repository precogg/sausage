#pragma once
// Collision shapes made from a game's own points: hulls, triangle meshes and heightfields. Only jolt_shim.cpp includes it.

#include "jolt_shim.h"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace colliders {

using namespace JPH;

constexpr uint32_t kMaxHullPoints = 1024;
constexpr uint32_t kMinSamples = 4; // along one side of a heightfield
constexpr uint32_t kMostDrawn = 2048; // triangles of one collider

inline Vec3 vec3(const SgV3 &v) { return Vec3(v.x, v.y, v.z); }
inline SgV3 v3(Vec3 v) { return { v.GetX(), v.GetY(), v.GetZ() }; }

// Names what a collider was made from. Two that are not the same never meet in practice: it has 128 bits.
struct Name {
    uint64_t a = 0x9ae16a3b2f90404fu, b = 0xc949c7dea91b8ff9u;

    bool operator==(const Name &o) const { return a == o.a && b == o.b; }
    void Mix(const void *data, size_t size) {
        const uint8_t *bytes = static_cast<const uint8_t *>(data);
        for (size_t at = 0; at < size; at += 8) {
            uint64_t v = 0;
            std::memcpy(&v, bytes + at, std::min<size_t>(8, size - at));
            a = (a ^ v) * 0x9e3779b97f4a7c15u;
            a ^= a >> 32;
            b = (b + v) * 0xd6e8feb86659fd93u;
            b ^= b >> 29;
        }
        a ^= size;
        b += size;
    }
};

// What a collider is, whichever world and id it is under. It is never changed once made.
struct Form {
    Name name;
    uint32_t kind = 0; // SG_SHAPE_*
    RefConst<Shape> shape;
    bool lent = false;      // a snapshot names it without holding it
    std::vector<SgV3> wire; // two points for each line, made when first asked for

    size_t Bytes() const { return shape->GetStats().mSizeBytes; }
};
using FormRef = std::shared_ptr<Form>;

inline bool is_surface(uint32_t kind) { return kind == SG_SHAPE_MESH || kind == SG_SHAPE_HEIGHTFIELD; }
inline bool is_collider(uint32_t kind) { return kind == SG_SHAPE_HULL || is_surface(kind); }

inline FormRef made(uint32_t kind, const Name &name, const ShapeSettings::ShapeResult &result) {
    if (result.HasError()) return nullptr;
    FormRef f = std::make_shared<Form>();
    f->name = name;
    f->kind = kind;
    f->shape = result.Get();
    return f;
}

// These return nothing when Jolt cannot make the shape. The caller has looked at every number.
inline FormRef hull(const Name &name, const SgV3 *points, size_t count, float radius) {
    ConvexHullShapeSettings s;
    AABox box;
    for (size_t i = 0; i < count; ++i) {
        s.mPoints.push_back(vec3(points[i]));
        box.Encapsulate(s.mPoints.back());
    }
    const float size = box.GetSize().ReduceMax();
    s.mMaxConvexRadius = radius;
    // Jolt's millimetre would flatten what is itself a few millimetres.
    s.mHullTolerance = std::min(s.mHullTolerance, 1.0e-3f * size);
    if (!(size > 1.0e-5f)) return nullptr;
    FormRef f = made(SG_SHAPE_HULL, name, s.Create());
    // Points in one plane make a hull without an inside, and so without a mass.
    return f && f->shape->GetVolume() > 1.0e-7f * size * size * size ? f : nullptr;
}

inline FormRef mesh(const Name &name, const SgV3 *vertices, size_t vertex_count, const uint32_t *indices, size_t index_count) {
    VertexList points;
    IndexedTriangleList triangles;
    points.reserve(vertex_count);
    triangles.reserve(index_count / 3);
    for (size_t i = 0; i < vertex_count; ++i) points.push_back(Float3(vertices[i].x, vertices[i].y, vertices[i].z));
    for (size_t i = 0; i + 2 < index_count; i += 3) triangles.push_back(IndexedTriangle(indices[i], indices[i + 1], indices[i + 2], 0));
    // This also drops triangles without an area and those that are there twice: nothing could tell that they are gone.
    MeshShapeSettings s(std::move(points), std::move(triangles));
    return made(SG_SHAPE_MESH, name, s.Create());
}

inline FormRef heightfield(const Name &name, const float *samples, uint32_t side, const SgV3 &offset, const SgV3 &scale) {
    HeightFieldShapeSettings s(samples, vec3(offset), vec3(scale), side);
    s.mBitsPerSample = 16; // Jolt's 8 are 4 mm off on a slope of a metre
    return made(SG_SHAPE_HEIGHTFIELD, name, s.Create());
}

template <class F> void each_triangle(const Shape &shape, F f) {
    Shape::GetTrianglesContext context;
    shape.GetTrianglesStart(context, AABox::sBiggest(), Vec3::sZero(), Quat::sIdentity(), Vec3::sOne());
    Float3 corners[3 * Shape::cGetTrianglesMinTrianglesRequested];
    const Vec3 center = shape.GetCenterOfMass();
    while (int n = shape.GetTrianglesNext(context, Shape::cGetTrianglesMinTrianglesRequested, corners))
        for (int i = 0; i < n; ++i) f(center + Vec3(corners[3 * i]), center + Vec3(corners[3 * i + 1]), center + Vec3(corners[3 * i + 2]));
}

// The collider as lines, in its own space: a hull's edges, or triangles. A mesh of more than kMostDrawn shows some of them,
// spread over all of it, and a large heightfield shows a coarser grid.
inline const std::vector<SgV3> &wire(Form &f) {
    if (!f.wire.empty()) return f.wire;
    struct Line { SgV3 a, b; };
    std::vector<Line> lines;
    auto less = [](const SgV3 &p, const SgV3 &q) { return std::memcmp(&p, &q, sizeof p) < 0; };
    auto add = [&](Vec3 p, Vec3 q) {
        SgV3 a = v3(p), b = v3(q);
        if (less(b, a)) std::swap(a, b);
        lines.push_back({ a, b });
    };
    if (f.kind == SG_SHAPE_HULL) {
        const auto &hull = static_cast<const ConvexHullShape &>(*f.shape);
        std::vector<uint> corner(hull.GetNumPoints());
        for (uint face = 0; face < hull.GetNumFaces(); ++face) {
            const uint n = hull.GetFaceVertices(face, (uint)corner.size(), corner.data());
            for (uint i = 0; i < n; ++i) add(hull.GetCenterOfMass() + hull.GetPoint(corner[i]), hull.GetCenterOfMass() + hull.GetPoint(corner[(i + 1) % n]));
        }
    } else {
        const uint32_t count = f.shape->GetStats().mNumTriangles;
        const uint32_t every = (count + kMostDrawn - 1) / kMostDrawn;
        if (f.kind == SG_SHAPE_HEIGHTFIELD && every > 1) {
            const auto &field = static_cast<const HeightFieldShape &>(*f.shape);
            uint side = field.GetSampleCount();
            // Jolt pads the last row and column with nothing.
            while (side > 1 && field.IsNoCollision(side - 1, 0)) side -= 1;
            const uint step = (side + 30) / 32;
            for (uint i = 0;; i = std::min(i + step, side - 1)) {
                for (uint k = 0; k + 1 < side; k += step) {
                    const uint next = std::min(k + step, side - 1);
                    add(field.GetPosition(i, k), field.GetPosition(i, next));
                    add(field.GetPosition(k, i), field.GetPosition(next, i));
                }
                if (i == side - 1) break;
            }
        } else {
            uint32_t n = 0;
            each_triangle(*f.shape, [&](Vec3 a, Vec3 b, Vec3 c) {
                if (n++ % every) return;
                add(a, b); add(b, c); add(c, a);
                if (f.kind != SG_SHAPE_MESH) return;
                // A pin on its front, as a mesh has only one side and a wrong winding is hard to see.
                const Vec3 out = (b - a).Cross(c - a), middle = (a + b + c) / 3.0f;
                const float area = out.Length();
                if (area > 0.0f) add(middle, middle + out / area * (0.15f * std::sqrt(area)));
            });
        }
    }
    // Neighbours share their edges.
    std::sort(lines.begin(), lines.end(), [&](const Line &x, const Line &y) { return std::memcmp(&x, &y, sizeof x) < 0; });
    lines.erase(std::unique(lines.begin(), lines.end(), [](const Line &x, const Line &y) { return !std::memcmp(&x, &y, sizeof x); }), lines.end());
    f.wire.reserve(lines.size() * 2);
    for (const Line &l : lines) { f.wire.push_back(l.a); f.wire.push_back(l.b); }
    return f.wire;
}

} // namespace colliders
