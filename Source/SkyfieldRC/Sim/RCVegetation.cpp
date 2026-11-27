#include "Sim/RCVegetation.h"

#include "Animation/TransformProviderData.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

ARCVegetation::ARCVegetation()
{
	PrimaryActorTick.bCanEverTick = false;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	RootComponent = Root;
}

void ARCVegetation::ClearSets()
{
	TArray<UPrimitiveComponent*> Old;
	GetComponents(Old);
	for (UPrimitiveComponent* C : Old)
	{
		if (C->IsA<UHierarchicalInstancedStaticMeshComponent>() || C->IsA<UInstancedSkinnedMeshComponent>())
		{
			RemoveInstanceComponent(C);
			C->DestroyComponent();
		}
	}
}

int32 ARCVegetation::AddSet(UStaticMesh* Mesh, const TArray<FTransform>& Transforms, float CullDistanceCm, bool bObstacle, bool bCastShadow,
                            float WindSwayDistanceCm)
{
	if (!Mesh || Transforms.IsEmpty()) return 0;
	const FName Name = MakeUniqueObjectName(this, UHierarchicalInstancedStaticMeshComponent::StaticClass(), Mesh->GetFName());
	UHierarchicalInstancedStaticMeshComponent* C = NewObject<UHierarchicalInstancedStaticMeshComponent>(this, Name, RF_Transactional);
	C->SetMobility(EComponentMobility::Static);
	C->SetupAttachment(RootComponent);
	C->SetStaticMesh(Mesh);
	C->SetCastShadow(bCastShadow);
	// Swaying (world position offset) would make every tree redraw its virtual shadow pages every
	// frame. Keep the cached shadow static instead: a few centimetres of sway don't show in it.
	C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Static;
	if (WindSwayDistanceCm > 0.f)
	{
		C->WorldPositionOffsetDisableDistance = FMath::RoundToInt(WindSwayDistanceCm);
	}
	if (CullDistanceCm > 0.f)
	{
		C->SetCullDistances(FMath::RoundToInt(CullDistanceCm * 0.8f), FMath::RoundToInt(CullDistanceCm));
	}
	if (bObstacle)
	{
		C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	}
	else
	{
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	C->SetCanEverAffectNavigation(false);
	AddInstanceComponent(C);
	C->RegisterComponent();
	C->AddInstances(Transforms, false, /*bWorldSpace*/ true);
	return C->GetInstanceCount();
}

int32 ARCVegetation::AddSetWithData(UStaticMesh* Mesh, const TArray<FTransform>& Transforms, const TArray<float>& CustomData,
                                    int32 NumCustomData, float CullDistanceCm, bool bCastShadow)
{
	if (!Mesh || Transforms.IsEmpty()) return 0;
	const FName Name = MakeUniqueObjectName(this, UHierarchicalInstancedStaticMeshComponent::StaticClass(), Mesh->GetFName());
	UHierarchicalInstancedStaticMeshComponent* C = NewObject<UHierarchicalInstancedStaticMeshComponent>(this, Name, RF_Transactional);
	C->SetMobility(EComponentMobility::Static);
	C->SetupAttachment(RootComponent);
	C->SetStaticMesh(Mesh);
	C->SetCastShadow(bCastShadow);
	C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Static;
	if (CullDistanceCm > 0.f)
	{
		C->SetCullDistances(FMath::RoundToInt(CullDistanceCm * 0.8f), FMath::RoundToInt(CullDistanceCm));
	}
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCanEverAffectNavigation(false);
	const int32 N = FMath::Max(0, NumCustomData);
	C->SetNumCustomDataFloats(N);
	AddInstanceComponent(C);
	C->RegisterComponent();
	C->AddInstances(Transforms, false, /*bWorldSpace*/ true);
	if (N > 0 && CustomData.Num() >= Transforms.Num() * N)
	{
		for (int32 i = 0; i < Transforms.Num(); ++i)
		{
			C->SetCustomData(i, MakeArrayView(CustomData.GetData() + static_cast<int64>(i) * N, N));
		}
	}
	return C->GetInstanceCount();
}

int32 ARCVegetation::AddSkinnedSet(USkeletalMesh* Mesh, UTransformProviderData* Animation, const TArray<FTransform>& Transforms,
                                   float CullDistanceCm, bool bCastShadow)
{
	if (!Mesh || Transforms.IsEmpty()) return 0;
	const FName Name = MakeUniqueObjectName(this, UInstancedSkinnedMeshComponent::StaticClass(), Mesh->GetFName());
	UInstancedSkinnedMeshComponent* C = NewObject<UInstancedSkinnedMeshComponent>(this, Name, RF_Transactional);
	// The instances never move; only their bones do, on the GPU (DynamicWind).
	C->SetMobility(EComponentMobility::Static);
	C->SetupAttachment(RootComponent);
	C->SetSkinnedAssetAndUpdate(Mesh);
	C->SetTransformProvider(Animation);
	C->SetCastShadow(bCastShadow);
	// As with the static trees: a swaying tree would redraw its shadow pages every frame.
	C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Static;
	if (CullDistanceCm > 0.f)
	{
		C->SetCullDistances(FMath::RoundToInt(CullDistanceCm * 0.8f), FMath::RoundToInt(CullDistanceCm));
	}
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision); // see AddCollisionSet
	C->SetCanEverAffectNavigation(false);
	AddInstanceComponent(C);
	C->RegisterComponent();
	// one animation index per instance (all 0: DynamicWind animates every instance itself)
	TArray<int32> AnimationIndices;
	AnimationIndices.SetNumZeroed(Transforms.Num());
	C->AddInstances(Transforms, AnimationIndices, /*bShouldReturnIds*/ false, /*bWorldSpace*/ true);
	return C->GetInstanceCount();
}

int32 ARCVegetation::AddCollisionSet(UStaticMesh* Mesh, const TArray<FTransform>& Transforms)
{
	if (!Mesh || Transforms.IsEmpty()) return 0;
	const FName Name = MakeUniqueObjectName(this, UHierarchicalInstancedStaticMeshComponent::StaticClass(),
	                                        FName(*(Mesh->GetName() + TEXT("_Collision"))));
	UHierarchicalInstancedStaticMeshComponent* C = NewObject<UHierarchicalInstancedStaticMeshComponent>(this, Name, RF_Transactional);
	C->SetMobility(EComponentMobility::Static);
	C->SetupAttachment(RootComponent);
	C->SetStaticMesh(Mesh);
	// never drawn; traces ignore visibility, so the aircraft still hits it
	C->SetVisibility(false);
	C->SetHiddenInGame(true);
	C->SetCastShadow(false);
	C->SetAffectDistanceFieldLighting(false);
	C->bAffectDynamicIndirectLighting = false;
	C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	C->SetCanEverAffectNavigation(false);
	C->ComponentTags.Add(TEXT("RCCollisionOnly"));
	AddInstanceComponent(C);
	C->RegisterComponent();
	C->AddInstances(Transforms, false, /*bWorldSpace*/ true);
	return C->GetInstanceCount();
}

int32 ARCVegetation::NumInstances() const
{
	TArray<const UPrimitiveComponent*> All;
	GetComponents(All);
	int32 N = 0;
	for (const UPrimitiveComponent* C : All)
	{
		if (C->ComponentHasTag(TEXT("RCCollisionOnly"))) continue;
		if (const UHierarchicalInstancedStaticMeshComponent* H = Cast<UHierarchicalInstancedStaticMeshComponent>(C)) N += H->GetInstanceCount();
		else if (const UInstancedSkinnedMeshComponent* S = Cast<UInstancedSkinnedMeshComponent>(C)) N += S->GetInstanceCount();
	}
	return N;
}
