#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RCEditorTools.generated.h"

class ALandscape;
class UMaterialInterface;
class UStaticMesh;

/** Editor helpers called from Content/Python/build_skyfield_level.py. They do nothing in a packaged game. */
UCLASS()
class SKYFIELDRC_API URCEditorTools : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Creates the valley landscape in WorldContext's level from Content/Raw/Valley_Heightmap.r16 (the same
	 * heights the flight model uses): 4033 x 4033 vertices, 1.5 m apart, centred on the origin.
	 * Returns null (and logs why) if the heightmap is missing or this is not an editor build.
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Editor")
	static ALandscape* ImportValleyLandscape(UObject* WorldContext, UMaterialInterface* Material);

	/**
	 * Turns on Nanite for every landscape in the level and builds the Nanite meshes (blocking).
	 * A 4033 x 4033 landscape drawn the classic way costs most of the frame in depth prepass and
	 * base pass; as Nanite it is a fraction of that. Returns the number of landscape proxies built.
	 * @param LODIndex  landscape LOD the Nanite mesh is made from. 0 = full resolution (needs >16 GB
	 *                  RAM for this landscape), 1 = every second vertex (3 m spacing, ~1/4 the memory).
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Editor")
	static int32 EnableLandscapeNanite(UObject* WorldContext, int32 LODIndex = 1);

	/**
	 * Replaces the mesh's simple collision with a tree shape fitted to its bounds: a trunk capsule
	 * and a stack of spheres for the crown (a cone for conifers, a rounded crown for broadleaf).
	 * The editor scripting collision functions refuse to run in a commandlet, so the level script
	 * uses this. Returns the number of shapes.
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Editor")
	static int32 SetTreeCollision(UStaticMesh* Mesh, bool bConifer);

	/**
	 * Builds Nanite static meshes from a mesh file in Content/Raw written by Tools/TerrainBuild
	 * (RCB2: the buildings' shells, or the window / door / chimney parts) into PackageFolder: one
	 * mesh per record, one material slot per surface kind it uses (SlotNames -> SlotMaterials),
	 * flat normals, two UV channels and vertex colours. Slots the file marks as solid get
	 * complex-as-simple collision (the aircraft's obstacle trace hits walls and roofs).
	 * Returns the meshes (not saved: the caller saves them).
	 */
	UFUNCTION(BlueprintCallable, Category = "SkyfieldRC|Editor")
	static TArray<UStaticMesh*> ImportMeshFile(const FString& RawFileName, const FString& PackageFolder, const TArray<FString>& SlotNames,
	                                           const TArray<UMaterialInterface*>& SlotMaterials);
};
