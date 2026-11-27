#include "Editor/RCEditorTools.h"

#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Landscape.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_EDITOR
#include "EngineUtils.h"
#include "LandscapeEditTypes.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "LandscapeSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/UObjectIterator.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "Materials/MaterialInterface.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogRCEditorTools, Log, All);

ALandscape* URCEditorTools::ImportValleyLandscape(UObject* WorldContext, UMaterialInterface* Material)
{
#if WITH_EDITOR
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World)
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("ImportValleyLandscape: no world"));
		return nullptr;
	}

	const FString File = FPaths::ProjectContentDir() / TEXT("Raw/Valley_Heightmap.r16");
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *File))
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("ImportValleyLandscape: cannot read %s"), *File);
		return nullptr;
	}

	// layout must match Valley_Heightmap.json and FRCEnvironment::LoadTerrain
	constexpr int32 QuadsPerSection = 63;
	constexpr int32 SectionsPerComponent = 2;
	constexpr int32 Components = 32;
	constexpr int32 Size = Components * SectionsPerComponent * QuadsPerSection + 1; // 4033
	constexpr double ScaleXY = 150.0;
	// vertical scale depends on the terrain's height range (real mountains need more than 150)
	double ScaleZ = 150.0;
	{
		FString JsonText;
		TSharedPtr<FJsonObject> Obj;
		if (FFileHelper::LoadFileToString(JsonText, *(FPaths::ProjectContentDir() / TEXT("Raw/Valley_Heightmap.json"))) &&
		    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Obj) && Obj.IsValid())
		{
			ScaleZ = Obj->GetNumberField(TEXT("zScale"));
		}
	}
	if (Bytes.Num() != Size * Size * 2)
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("ImportValleyLandscape: %s has %d bytes, expected %d"), *File, Bytes.Num(), Size * Size * 2);
		return nullptr;
	}

	// row-major, X (north) fastest, little-endian 16 bit: the order ALandscapeProxy::Import expects
	TArray<uint16> Heights;
	Heights.SetNumUninitialized(Size * Size);
	FMemory::Memcpy(Heights.GetData(), Bytes.GetData(), Bytes.Num());
	Bytes.Empty();

	TMap<FGuid, TArray<uint16>> HeightDataPerLayer;
	HeightDataPerLayer.Add(FGuid(), MoveTemp(Heights));
	TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayersPerLayer;
	MaterialLayersPerLayer.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());

	const double Half = (Size - 1) * 0.5 * ScaleXY; // 302400 cm
	ALandscape* Landscape = World->SpawnActor<ALandscape>(FVector(-Half, -Half, 0.0), FRotator::ZeroRotator);
	if (!Landscape)
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("ImportValleyLandscape: could not spawn the landscape"));
		return nullptr;
	}
	Landscape->LandscapeMaterial = Material;
	Landscape->SetActorRelativeScale3D(FVector(ScaleXY, ScaleXY, ScaleZ));
	Landscape->StaticLightingLOD = 2;
	Landscape->Import(FGuid::NewGuid(), 0, 0, Size - 1, Size - 1, SectionsPerComponent, QuadsPerSection, HeightDataPerLayer, *File, MaterialLayersPerLayer,
	                  ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
	if (ULandscapeInfo* Info = Landscape->GetLandscapeInfo())
	{
		Info->UpdateLayerInfoMap(Landscape);
	}
	Landscape->SetActorLabel(TEXT("Valley"));
	UE_LOG(LogRCEditorTools, Display, TEXT("ImportValleyLandscape: %d x %d vertices imported, z scale %.0f"), Size, Size, ScaleZ);
	return Landscape;
#else
	return nullptr;
#endif
}

int32 URCEditorTools::EnableLandscapeNanite(UObject* WorldContext, int32 LODIndex)
{
#if WITH_EDITOR
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	ULandscapeSubsystem* Subsystem = World ? World->GetSubsystem<ULandscapeSubsystem>() : nullptr;
	if (!Subsystem)
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("EnableLandscapeNanite: no world / landscape subsystem"));
		return 0;
	}
	// bEnableNanite is protected and has no setter: go through reflection, as the details panel does
	FBoolProperty* Prop = FindFProperty<FBoolProperty>(ALandscapeProxy::StaticClass(), TEXT("bEnableNanite"));
	if (!Prop)
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("EnableLandscapeNanite: ALandscapeProxy::bEnableNanite not found"));
		return 0;
	}
	FIntProperty* LodProp = FindFProperty<FIntProperty>(ALandscapeProxy::StaticClass(), TEXT("NaniteLODIndex"));
	TArray<ALandscapeProxy*> Proxies;
	for (TActorIterator<ALandscapeProxy> It(World); It; ++It)
	{
		ALandscapeProxy* Proxy = *It;
		if (LodProp && LodProp->GetPropertyValue_InContainer(Proxy) != LODIndex)
		{
			Proxy->Modify();
			LodProp->SetPropertyValue_InContainer(Proxy, LODIndex);
			FPropertyChangedEvent Event(LodProp);
			Proxy->PostEditChangeProperty(Event);
		}
		if (!Proxy->IsNaniteEnabled())
		{
			Proxy->Modify();
			Prop->SetPropertyValue_InContainer(Proxy, true);
			FPropertyChangedEvent Event(Prop);
			Proxy->PostEditChangeProperty(Event);
		}
		Proxies.Add(Proxy);
	}
	Subsystem->BuildNanite(UE::Landscape::EBuildFlags::WriteFinalLog, Proxies);
	UE_LOG(LogRCEditorTools, Display, TEXT("EnableLandscapeNanite: %d landscape proxies"), Proxies.Num());
	return Proxies.Num();
#else
	return 0;
#endif
}

int32 URCEditorTools::SetTreeCollision(UStaticMesh* Mesh, bool bConifer)
{
#if WITH_EDITOR
	if (!Mesh) return 0;
	const FBox Box = Mesh->GetBoundingBox();
	if (!Box.IsValid) return 0;
	const FVector Size = Box.GetSize();
	const double Z0 = Box.Min.Z;
	const double H = Size.Z;
	const double R = 0.5 * FMath::Min(Size.X, Size.Y) * 0.85; // crown radius, a little inside the leaf tips
	const FVector2D C(Box.GetCenter().X, Box.GetCenter().Y);
	if (H <= 1.0 || R <= 1.0) return 0;

	Mesh->Modify();
	if (!Mesh->GetBodySetup()) Mesh->CreateBodySetup();
	UBodySetup* Body = Mesh->GetBodySetup();
	Body->Modify();
	Body->RemoveSimpleCollision();
	FKAggregateGeom& Geom = Body->AggGeom;

	// crown: overlapping spheres along the height
	const double CrownBottom = Z0 + H * (bConifer ? 0.10 : 0.35);
	const int32 NumSpheres = bConifer ? 7 : 3;
	for (int32 i = 0; i < NumSpheres; ++i)
	{
		const double T = (i + 0.5) / NumSpheres; // 0 bottom .. 1 top of the crown
		const double Z = CrownBottom + T * (Box.Max.Z - CrownBottom);
		double Radius;
		if (bConifer)
		{
			Radius = FMath::Max(R * (1.0 - T) + R * 0.08, 10.0); // cone
		}
		else
		{
			Radius = R * (0.75 + 0.25 * FMath::Sin(PI * T)); // rounded crown
		}
		Radius = FMath::Min(Radius, Box.Max.Z - Z + Radius * 0.3); // keep the top inside the tree
		FKSphereElem Sphere(static_cast<float>(Radius));
		Sphere.Center = FVector(C.X, C.Y, Z);
		Geom.SphereElems.Add(Sphere);
	}

	// trunk: a thin capsule from the ground into the crown
	FKSphylElem Trunk;
	Trunk.Radius = static_cast<float>(FMath::Clamp(R * 0.06, 6.0, 40.0));
	Trunk.Length = static_cast<float>(FMath::Max(CrownBottom - Z0, 10.0));
	Trunk.Center = FVector(C.X, C.Y, Z0 + Trunk.Length * 0.5 + Trunk.Radius);
	Geom.SphylElems.Add(Trunk);

	Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
	Body->InvalidatePhysicsData();
	Body->CreatePhysicsMeshes();
	Mesh->SetCustomizedCollision(true); // keep it on reimport
	Mesh->MarkPackageDirty();
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		if (It->GetStaticMesh() == Mesh) It->RecreatePhysicsState();
	}
	return Geom.SphereElems.Num() + Geom.SphylElems.Num();
#else
	return 0;
#endif
}

TArray<UStaticMesh*> URCEditorTools::ImportMeshFile(const FString& RawFileName, const FString& PackageFolder, const TArray<FString>& SlotNames,
                                                    const TArray<UMaterialInterface*>& SlotMaterials)
{
	TArray<UStaticMesh*> Out;
#if WITH_EDITOR
	const FString File = FPaths::ProjectContentDir() / TEXT("Raw") / RawFileName;
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *File) || Data.Num() < 12 || FMemory::Memcmp(Data.GetData(), "RCB2", 4) != 0)
	{
		UE_LOG(LogRCEditorTools, Error, TEXT("ImportMeshFile: %s missing or not an RCB2 file"), *File);
		return Out;
	}
	int64 Pos = 4;
	bool bBad = false;
	auto Need = [&](int64 N) {
		if (Pos + N > Data.Num()) bBad = true;
		return !bBad;
	};
	auto ReadI = [&]() {
		int32 V = 0;
		if (Need(4))
		{
			FMemory::Memcpy(&V, Data.GetData() + Pos, 4);
			Pos += 4;
		}
		return V;
	};
	auto ReadF = [&]() {
		float V = 0.f;
		if (Need(4))
		{
			FMemory::Memcpy(&V, Data.GetData() + Pos, 4);
			Pos += 4;
		}
		return V;
	};
	auto ReadB = [&]() {
		uint8 V = 0;
		if (Need(1)) V = Data[Pos++];
		return V;
	};
	auto ReadS = [&]() {
		const int32 Len = ReadI();
		if (Len <= 0 || !Need(Len)) return FString();
		const FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Data.GetData() + Pos), Len);
		Pos += Len;
		return FString(Conv.Length(), Conv.Get());
	};

	// surface kinds (slots) shared by every mesh in the file
	const int32 NumSlots = ReadI();
	TArray<FName> Slot;
	TArray<bool> SlotSolid;
	TArray<UMaterialInterface*> SlotMat;
	for (int32 i = 0; i < NumSlots && !bBad; ++i)
	{
		const FString Name = ReadS();
		Slot.Add(FName(*Name));
		SlotSolid.Add(ReadB() != 0);
		const int32 M = SlotNames.IndexOfByKey(Name);
		SlotMat.Add(SlotMaterials.IsValidIndex(M) ? SlotMaterials[M] : nullptr);
		if (!SlotMat.Last()) UE_LOG(LogRCEditorTools, Warning, TEXT("ImportMeshFile: no material for slot %s"), *Name);
	}

	const int32 NumMeshes = ReadI();
	for (int32 Mi = 0; Mi < NumMeshes && !bBad; ++Mi)
	{
		const FString Name = ReadS();
		const int32 NumTris = ReadI();
		if (Name.IsEmpty() || NumTris < 0 || !Need(static_cast<int64>(NumTris) * 97)) break;

		FMeshDescription MD;
		FStaticMeshAttributes Attr(MD);
		Attr.Register();
		TVertexAttributesRef<FVector3f> VPos = Attr.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> VNormal = Attr.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector2f> VUV = Attr.GetVertexInstanceUVs();
		VUV.SetNumChannels(2);
		TVertexInstanceAttributesRef<FVector4f> VColor = Attr.GetVertexInstanceColors();
		TPolygonGroupAttributesRef<FName> GroupNames = Attr.GetPolygonGroupMaterialSlotNames();
		TMap<int32, FPolygonGroupID> Groups;
		TArray<int32> GroupSlot; // slot of each polygon group, in creation order
		MD.ReserveNewVertices(NumTris * 3);
		MD.ReserveNewVertexInstances(NumTris * 3);
		MD.ReserveNewTriangles(NumTris);
		for (int32 t = 0; t < NumTris; ++t)
		{
			const int32 S = FMath::Clamp<int32>(ReadB(), 0, FMath::Max(0, NumSlots - 1));
			FVector3f P[3];
			FVector2f UV0[3], UV1[3];
			FColor C[3];
			for (int32 k = 0; k < 3; ++k)
			{
				// one read per statement: the order of evaluation of function arguments is unspecified
				const float X = ReadF();
				const float Y = ReadF();
				const float Z = ReadF();
				P[k] = FVector3f(X, Y, Z);
				const float U0 = ReadF();
				const float V0 = ReadF();
				UV0[k] = FVector2f(U0, V0);
				const float U1 = ReadF();
				const float V1 = ReadF();
				UV1[k] = FVector2f(U1, V1);
				const uint8 R = ReadB();
				const uint8 G = ReadB();
				const uint8 B = ReadB();
				const uint8 A = ReadB();
				C[k] = FColor(R, G, B, A);
			}
			FVector3f N = FVector3f::CrossProduct(P[2] - P[0], P[1] - P[0]);
			if (!N.Normalize()) continue; // degenerate
			FPolygonGroupID* Found = Groups.Find(S);
			if (!Found)
			{
				const FPolygonGroupID G = MD.CreatePolygonGroup();
				GroupNames[G] = Slot.IsValidIndex(S) ? Slot[S] : FName(TEXT("Default"));
				GroupSlot.Add(S);
				Found = &Groups.Add(S, G);
			}
			TArray<FVertexInstanceID, TFixedAllocator<3>> Inst;
			for (int32 k = 0; k < 3; ++k)
			{
				const FVertexID V = MD.CreateVertex();
				VPos[V] = P[k];
				const FVertexInstanceID I = MD.CreateVertexInstance(V);
				VNormal[I] = N; // flat: walls, frames and roof planes stay crisp
				VUV.Set(I, 0, UV0[k]);
				VUV.Set(I, 1, UV1[k]);
				// the build stores colours as sRGB bytes: this way the material reads the file's bytes / 255
				VColor[I] = FVector4f(FLinearColor::FromSRGBColor(C[k]));
				Inst.Add(I);
			}
			MD.CreateTriangle(*Found, Inst);
		}
		if (GroupSlot.IsEmpty()) continue;

		const FString PackageName = PackageFolder / Name;
		UPackage* Package = CreatePackage(*PackageName);
		UStaticMesh* SM = FindObject<UStaticMesh>(Package, *Name);
		if (!SM) SM = NewObject<UStaticMesh>(Package, *Name, RF_Public | RF_Standalone);
		SM->PreEditChange(nullptr);
		SM->GetStaticMaterials().Reset();
		bool bAnySolid = false;
		for (int32 g = 0; g < GroupSlot.Num(); ++g)
		{
			const int32 S = GroupSlot[g];
			const FName SlotName = Slot.IsValidIndex(S) ? Slot[S] : FName(TEXT("Default"));
			SM->GetStaticMaterials().Add(FStaticMaterial(SlotMat.IsValidIndex(S) ? SlotMat[S] : nullptr, SlotName, SlotName));
			bAnySolid |= SlotSolid.IsValidIndex(S) && SlotSolid[S];
		}
		SM->SetNumSourceModels(1);
		FStaticMeshSourceModel& Src = SM->GetSourceModel(0);
		Src.BuildSettings.bRecomputeNormals = false;
		Src.BuildSettings.bRecomputeTangents = true;
		Src.BuildSettings.bGenerateLightmapUVs = false;
		Src.BuildSettings.bRemoveDegenerates = true;
		Src.BuildSettings.bUseFullPrecisionUVs = true; // metres along walls and roofs, far from 0
		SM->CreateMeshDescription(0, MoveTemp(MD));
		SM->CommitMeshDescription(0);
		// only the solid surfaces (walls, roofs) block the aircraft; frames and trim do not
		for (int32 g = 0; g < GroupSlot.Num(); ++g)
		{
			FMeshSectionInfo Info = SM->GetSectionInfoMap().Get(0, g);
			Info.MaterialIndex = g;
			Info.bEnableCollision = SlotSolid.IsValidIndex(GroupSlot[g]) && SlotSolid[GroupSlot[g]];
			Info.bCastShadow = true;
			SM->GetSectionInfoMap().Set(0, g, Info);
		}
		SM->GetOriginalSectionInfoMap().CopyFrom(SM->GetSectionInfoMap());
		FMeshNaniteSettings Nanite = SM->GetNaniteSettings();
		Nanite.bEnabled = true;
		SM->SetNaniteSettings(Nanite);
		SM->CreateBodySetup();
		SM->GetBodySetup()->CollisionTraceFlag = bAnySolid ? CTF_UseComplexAsSimple : CTF_UseSimpleAsComplex;
		SM->Build(true);
		SM->PostEditChange();
		SM->MarkPackageDirty();
		FAssetRegistryModule::AssetCreated(SM);
		Out.Add(SM);
	}
	if (bBad) UE_LOG(LogRCEditorTools, Error, TEXT("ImportMeshFile: %s is cut short"), *File);
	UE_LOG(LogRCEditorTools, Display, TEXT("ImportMeshFile: %s -> %d meshes"), *RawFileName, Out.Num());
#endif
	return Out;
}
