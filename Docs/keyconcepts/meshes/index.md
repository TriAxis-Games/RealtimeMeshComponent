---
title: Meshes
description: How mesh data is represented in RMC. Vertex and index buffers, winding order, and poly groups.
---

Mesh data in RMC is stored as an indexed triangle list. That means two buffers working together.

**The vertex buffer** holds all the unique points of your mesh. Ideally there are no duplicates, though note that a vertex is only "the same" if *every* one of its attributes matches. Two points in the same position but with different normals are two different vertices.

Each vertex can carry:

1. **Position**: where the vertex sits in object space, as X, Y, Z.
2. **Normal**: the direction the surface faces at this vertex. For smooth shading, neighbouring triangles share a common normal. Also called Tangent-Z.
3. **Tangent**: the "forward" direction along the surface, used for normal mapping. Also called Tangent-X.
4. **UV coordinates, 1 to 8 channels**: also called texture coordinates. These say which part of a texture lands on this vertex. You can also use them to smuggle arbitrary data into a material and read it back with a TextureCoordinate node.
5. **Color**: vertex color. Again, useful either as an actual color or as a way to pass data to the material.

**The index buffer** says which vertices make up which triangles. It is a flat list of integers, and every group of three describes one triangle.

The picture below shows two triangles sharing an edge. That takes 6 entries in the index buffer but only 4 vertices, because the two along the shared edge get reused.

![Indexed triangle list](./triangle-list.svg)

## Winding order

The order you list a triangle's three indices in matters, because of an optimisation called backface culling. The renderer skips triangles that face away from the camera, and it works out which way a triangle faces from the order of its points.

In RMC, a triangle whose points read counter-clockwise on screen faces the camera. If they read clockwise, it faces away and is not drawn.

So: **index your vertices counter-clockwise** as seen from the side you want to be visible. If a mesh comes out invisible when you know the geometry is right, this is almost always why.

## Poly groups

Poly groups let you split one mesh into pieces that render separately, usually so each piece can have its own material.

You add an extra index stream with one entry per triangle, holding that triangle's group number. RMC then turns each group into its own section automatically, so a single set of buffers can render as a car body, its windows, and its tyres, each with a different material.

RMC assumes the triangles of a group are contiguous in the buffer. If a group's triangles are split into several runs, only the first run draws, and a warning is logged. If you build them out of order, sort them with `RealtimeMeshAlgo::OrganizeTrianglesByPolyGroup` (`Mesh/RealtimeMeshPolyGroupUtils.h`).

`ARealtimeMeshExample_Simple_HelloTriangle` (`Source/RealtimeMeshExamples/Private/Simple/RealtimeMeshExample_Simple_HelloTriangle.cpp`) shows this in miniature, tagging a triangle and its reversed copy into two different groups.

## Further reading

* Triangle primitives, if you want the graphics-API level detail:

    <https://www.khronos.org/opengl/wiki/Primitive#Triangle_primitives>

* Winding order and face culling:

    <https://www.khronos.org/opengl/wiki/Face_Culling>
