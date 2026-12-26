#include "ElementRefs.h"

#include "brush/MeshElements.h"

std::vector<SelectableRef> RefsToAllElements(const BrushMesh& mesh, const Transform3f& transform,
                                             RegistryId registry, EntityId entity, MeshElementKind kind)
{
    std::vector<SelectableRef> refs;
    switch (kind)
    {
    case MeshElementKind::Object:
        refs.push_back(SelectableRef::EntitySelection(registry, entity));
        break;
    case MeshElementKind::Vertex:
        for (const VertexElement& vertex : MeshElements::Vertices(mesh, transform))
            refs.push_back(SelectableRef::VertexSelection(registry, entity, vertex.Index));
        break;
    case MeshElementKind::Edge:
        for (const EdgeElement& edge : MeshElements::Edges(mesh, transform))
            refs.push_back(SelectableRef::EdgeSelection(registry, entity, edge.Index));
        break;
    case MeshElementKind::Face:
        for (const FaceElement& face : MeshElements::Faces(mesh, transform))
            refs.push_back(SelectableRef::FaceSelection(registry, entity, face.Index));
        break;
    }
    return refs;
}
