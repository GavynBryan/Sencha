add_library(particle_authoring STATIC
    src/authoring/ParticleEffectWorkbench.cpp
    src/authoring/ParticleEmitterEdits.cpp
    src/authoring/ParticleExplorers.cpp
    src/authoring/ParticleLifeCurves.cpp
    src/authoring/ParticlePreviewControls.cpp
    src/authoring/ParticlePreviewMarks.cpp
    src/authoring/ParticlePreviewSession.cpp
    src/authoring/ParticleSubtypeAuthoring.cpp)
target_link_libraries(particle_authoring PUBLIC editor_common)
target_include_directories(particle_authoring PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
sencha_warnings(particle_authoring)

# The particle workspace's shell, linked by the application that hosts it.
add_library(particle_editor STATIC
    src/ParticleWorkspace.cpp
    src/render/ParticlePreviewRenderFeature.cpp)
target_link_libraries(particle_editor PUBLIC particle_authoring editor_common)
sencha_warnings(particle_editor)
