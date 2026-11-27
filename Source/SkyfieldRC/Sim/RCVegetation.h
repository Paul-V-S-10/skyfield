// Skyfield RC - trees and shrubs scattered over the valley by
// Content/Python/build_skyfield_level.py. One instanced component per mesh; the
// components are saved with the level.
//
// Two kinds of trees:
//  - static meshes (Poly Haven shrubs, the fallback fir): hierarchical instanced static
//    meshes that sway through their material (M_RCFoliage / M_RCBark);
//  - Megaplants trees from Fab (Norway spruce, silver birch): skeletal meshes drawn as
//    instanced skinned meshes, bent by the DynamicWind plugin on the GPU.
//
// Trees block line traces, so the aircraft's obstacle check reports "hit a tree". Skinned
// trees have no collision of their own: each one gets an invisible stand-in mesh of the
// same size (AddCollisionSet). Grass is not here: it is landscape grass, generated around
// the camera from the ground material.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "RCVegetation.generated.h"

class UHierarchicalInstancedStaticMeshComponent;
class USkeletalMesh;
class UStaticMesh;
class UTransformProviderData;

UCLASS()
class SKYFIELDRC_API ARCVegetation : public AActor
{
	GENERATED_BODY()

public:
	ARCVegetation();

	/** Removes all instance components (editor). */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Vegetation")
	void ClearSets();

	/**
	 * Adds one mesh with its instances (world transforms).
	 * @param CullDistanceCm   instances fade out / are culled beyond this distance (0 = never)
	 * @param bObstacle        blocks the aircraft (query-only collision)
	 * @param WindSwayDistanceCm  wind sway (material world position offset) only within this distance (0 = everywhere)
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Vegetation")
	int32 AddSet(UStaticMesh* Mesh, const TArray<FTransform>& Transforms, float CullDistanceCm, bool bObstacle, bool bCastShadow,
	             float WindSwayDistanceCm = 0.f);

	/**
	 * Adds one skeletal tree mesh (Megaplants) drawn as instances.
	 * @param Animation  bone animation source, normally a DynamicWindData asset (wind on the GPU)
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Vegetation")
	int32 AddSkinnedSet(USkeletalMesh* Mesh, UTransformProviderData* Animation, const TArray<FTransform>& Transforms,
	                    float CullDistanceCm, bool bCastShadow);

	/**
	 * Like AddSet without collision, plus per-instance data for the material (PerInstanceCustomData):
	 * NumCustomData floats per instance, CustomData holding them one instance after another.
	 * Used for the buildings' windows, doors and chimneys.
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Vegetation")
	int32 AddSetWithData(UStaticMesh* Mesh, const TArray<FTransform>& Transforms, const TArray<float>& CustomData, int32 NumCustomData,
	                     float CullDistanceCm, bool bCastShadow);

	/** Adds invisible instances that only block traces: stand-ins for trees without collision. */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Vegetation")
	int32 AddCollisionSet(UStaticMesh* Mesh, const TArray<FTransform>& Transforms);

	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Vegetation")
	int32 NumInstances() const;
};
