add_subdirectory(TransformHierarchyStressTest)
add_subdirectory(EcsBenchmark)
add_subdirectory(JobSystemBenchmark)
# These two cook their own content at startup.
if(TARGET sencha::cook)
    add_subdirectory(AudioTest)
    add_subdirectory(CubeDemo)
endif()
