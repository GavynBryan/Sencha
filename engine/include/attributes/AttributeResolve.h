#pragma once

class AttributeRegistry;
class StoragePartitionSet;
class World;
struct AttributeSet;

// Holds each attribute's Base and Current within its range and its bounds, a
// bounding attribute first. A bound outside the range counts as the range's
// edge; where bounds disagree the upper wins. A NaN Base takes its default and a
// NaN Current its Base.
void ClampAttributeSet(const AttributeRegistry& registry, AttributeSet& set);

void ResolveAttributes(World& world);
void ResetAttributesToBase(World& world);
void ClampAttributes(World& world);

// Runtime scheduled variants. They visit only chunks owned by the phase's
// active partitions; dormant zones do no attribute work.
void ResolveAttributes(World& world, const StoragePartitionSet& partitions);
void ResetAttributesToBase(World& world, const StoragePartitionSet& partitions);
void ClampAttributes(World& world, const StoragePartitionSet& partitions);
