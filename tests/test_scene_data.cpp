// Small checks on CPU-side data: meshes, lights and the deletion queue.
#include <adventure/render/DeletionQueue.h>
#include <adventure/render/Light.h>
#include <adventure/render/Mesh.h>

#include <doctest/doctest.h>
#include <glm/geometric.hpp>

#include <string>
#include <vector>

TEST_CASE("makeCube: 24 vertices (4 per face) and 36 indices, all valid") {
    const ae::MeshData cube = ae::makeCube(2.0f);
    CHECK(cube.vertices.size() == 24);
    CHECK(cube.indices.size() == 36);
    for (uint32_t index : cube.indices) {
        CHECK(index < cube.vertices.size());
    }
    for (const ae::Vertex& v : cube.vertices) {
        CHECK(glm::length(v.normal) == doctest::Approx(1.0f));
        CHECK(std::abs(v.position.x) == doctest::Approx(1.0f));  // size 2 -> corners at +-1
    }
}

TEST_CASE("makeCube winds front faces counter-clockwise (outward normals)") {
    const ae::MeshData cube = ae::makeCube(1.0f);
    for (size_t i = 0; i < cube.indices.size(); i += 3) {
        const glm::vec3 a = cube.vertices[cube.indices[i]].position;
        const glm::vec3 b = cube.vertices[cube.indices[i + 1]].position;
        const glm::vec3 c = cube.vertices[cube.indices[i + 2]].position;
        const glm::vec3 faceNormal = glm::cross(b - a, c - a);
        CHECK(glm::dot(faceNormal, cube.vertices[cube.indices[i]].normal) > 0.0f);
    }
}

TEST_CASE("makePlane faces up") {
    const ae::MeshData plane = ae::makePlane(10.0f, 5.0f);
    REQUIRE_FALSE(plane.vertices.empty());
    for (const ae::Vertex& v : plane.vertices) {
        CHECK(v.normal.y == doctest::Approx(1.0f));
        CHECK(v.position.y == 0.0f);
    }
}

TEST_CASE("Light::make gives each type sensible defaults") {
    const ae::Light sun = ae::Light::make(ae::LightType::Directional, {});
    const ae::Light bulb = ae::Light::make(ae::LightType::Point, {1, 2, 3});
    const ae::Light spot = ae::Light::make(ae::LightType::Spot, {});
    CHECK(sun.type == ae::LightType::Directional);
    CHECK(bulb.position.y == 2.0f);
    CHECK(bulb.intensity > sun.intensity);  // point lights fade with distance, so start brighter
    CHECK(spot.innerConeDegrees < spot.outerConeDegrees);
    CHECK(std::string(ae::lightTypeName(ae::LightType::Spot)) == "Spot");
}

TEST_CASE("DeletionQueue runs newest first, then empties") {
    std::vector<int> order;
    ae::DeletionQueue queue;
    queue.push([&] { order.push_back(1); });
    queue.push([&] { order.push_back(2); });
    queue.push([&] { order.push_back(3); });
    CHECK_FALSE(queue.empty());
    queue.flush();
    CHECK(order == std::vector<int>{3, 2, 1});
    CHECK(queue.empty());
    queue.flush();  // flushing again does nothing
    CHECK(order.size() == 3);
}
