#include "Aircraft/RCAircraftPawn.h"

#include "Audio/RCSound.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Game/RCGameMode.h"
#include "Game/RCPlayerController.h"
#include "LandscapeProxy.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sim/RCEnvironment.h"

namespace
{
constexpr double GRCFdmStep = 1.0 / 360.0; // CRRCSim default flight model step
constexpr double GRCFtToCm = crrc::FT_TO_M * 100.0;

const TCHAR* const GRCPaintMaterial = TEXT("/Game/SkyfieldRC/Materials/M_RCPaint.M_RCPaint");
const TCHAR* const GRCFallbackMaterial = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
const TCHAR* const GRCGlassMaterial = TEXT("/Game/SkyfieldRC/Materials/M_RCGlass.M_RCGlass");
const TCHAR* const GRCDiscMaterial = TEXT("/Game/SkyfieldRC/Materials/M_RCPropDisc.M_RCPropDisc");

FVector RCNedFtToUE(const crrc::V3& P) { return FVector(P[0] * GRCFtToCm, P[1] * GRCFtToCm, -P[2] * GRCFtToCm); }

/** Same hash as the web version, so each model keeps its colour scheme. */
uint32 RCNameHash(const FString& S)
{
	uint32 H = 2166136261u;
	for (TCHAR C : S) H = (H ^ static_cast<uint32>(C)) * 16777619u;
	return H;
}

ERCAircraftKind RCKindOf(const FRCModelEntry& E)
{
	const FString C = FString::Join(E.Categories, TEXT(" ")).ToLower();
	if (C.Contains(TEXT("flying wing"))) return ERCAircraftKind::Wing;
	if (E.Name.Contains(TEXT("biplane"), ESearchCase::IgnoreCase)) return ERCAircraftKind::Biplane;
	if (C.Contains(TEXT("glider")) && !C.Contains(TEXT("sports"))) return ERCAircraftKind::Glider;
	return ERCAircraftKind::Sport;
}
} // namespace

ARCAircraftPawn::ARCAircraftPawn()
{
	PrimaryActorTick.bCanEverTick = true;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;

	EngineSound = CreateDefaultSubobject<URCSynthSound>(TEXT("EngineSound"));
	EngineSound->SetKind(ERCSoundKind::Aircraft);
	EngineSound->SetupAttachment(Root);
	AmbienceSound = CreateDefaultSubobject<URCSynthSound>(TEXT("AmbienceSound"));
	AmbienceSound->SetKind(ERCSoundKind::Ambience);
	AmbienceSound->SetupAttachment(Root);
}

void ARCAircraftPawn::UpdateSound(float Dt)
{
	if (!EngineSound || !AmbienceSound) return;
	FRCSoundParams& P = EngineSound->Params;
	const ARCGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ARCGameMode>() : nullptr;
	const float Volume = GM ? GM->SoundVolume : 1.f;
	// the menus (showcase) have their own music: no motor or wind there
	const bool bSilent = bPaused || bShowcase || !Fdm;
	P.Gain = bSilent ? 0.f : Volume;
	AmbienceSound->Params.Gain = bPaused || bShowcase ? 0.f : Volume;
	if (GM)
	{
		AmbienceSound->Params.Wind = GM->WindSpeed;
		AmbienceSound->Params.Gustiness = GM->Turbulence;
	}
	if (!Fdm) return;

	const bool bFlying = FlightState == ERCFlightState::Flying;
	const double Rps = bFlying && HasMotor() ? PropRpm() / 60.0 : 0.0;
	P.PropRps = static_cast<float>(Rps);
	P.Blades = 2.f;
	P.TipSpeed = static_cast<float>(PI * AircraftSpec.PropD * Rps);
	// motor load: current relative to the highest current seen with this aircraft
	const double Amps = bFlying ? MotorCurrentA() : 0.0;
	PeakCurrentA = FMath::Max(PeakCurrentA, Amps);
	P.MotorLoad = static_cast<float>(Amps / FMath::Max(PeakCurrentA, 3.0));
	P.Airspeed = bFlying ? static_cast<float>(AirspeedMs()) : 0.f;
	// wheels (or the belly) on the ground: rumble with the ground speed
	const FVector V = VelocityUE() * 0.01; // m/s
	const bool bOnGround = bFlying && HeightAglM() < 0.6 && FMath::Abs(V.Z) < 1.5;
	P.GroundRoll = bOnGround ? static_cast<float>(FVector2D(V.X, V.Y).Size()) : 0.f;

	// Doppler at the listener (the camera): f' = f (c + listener speed towards the source) / (c - source speed towards the listener)
	float Doppler = 1.f;
	if (const APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		FVector ListenerPos, Front, Right;
		PC->GetAudioListenerPosition(ListenerPos, Front, Right);
		FVector ListenerVel = Dt > 0.f && bHaveListener ? (ListenerPos - LastListenerPos) / Dt * 0.01 : FVector::ZeroVector;
		if (ListenerVel.Size() > 150.0) ListenerVel = FVector::ZeroVector; // camera cut, not motion
		LastListenerPos = ListenerPos;
		bHaveListener = true;
		const FVector ToListener = (ListenerPos - GetActorLocation()).GetSafeNormal();
		if (!ToListener.IsNearlyZero() && bFlying)
		{
			constexpr double C = 343.0; // speed of sound, m/s
			const double SourceTowards = FMath::Min(FVector::DotProduct(V, ToListener), 0.8 * C);
			const double ListenerTowards = FVector::DotProduct(ListenerVel, -ToListener);
			Doppler = static_cast<float>((C + ListenerTowards) / (C - SourceTowards));
		}
	}
	P.Doppler = Doppler;

	// rc.SoundDebug 1: log what the sound is fed, twice a second
	static IConsoleVariable* DebugVar = IConsoleManager::Get().RegisterConsoleVariable(
		TEXT("rc.SoundDebug"), 0, TEXT("1: log the engine sound parameters twice a second"), ECVF_Default);
	SoundDebugTimer += Dt;
	if (DebugVar && DebugVar->GetInt() != 0 && SoundDebugTimer >= 0.5f)
	{
		SoundDebugTimer = 0.f;
		UE_LOG(LogTemp, Display, TEXT("RCSound: t=%.2f rps=%.1f tone=%.1fHz doppler=%.4f dist=%.1fm air=%.1f roll=%.1f load=%.2f"),
		       GetWorld()->GetTimeSeconds(), P.PropRps.load(), P.PropRps.load() * 2.f * Doppler, Doppler,
		       bHaveListener ? (LastListenerPos - GetActorLocation()).Size() * 0.01 : -1.0, P.Airspeed.load(), P.GroundRoll.load(),
		       P.MotorLoad.load());
	}
}

TArray<FRCModelEntry> ARCAircraftPawn::LoadModelIndex()
{
	TArray<FRCModelEntry> Out;
	FString Text;
	const FString Path = FPaths::ProjectContentDir() / TEXT("CRRCSim/Models/index.json");
	if (!FFileHelper::LoadFileToString(Text, *Path)) return Out;
	TArray<TSharedPtr<FJsonValue>> Items;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Items)) return Out;
	for (const TSharedPtr<FJsonValue>& V : Items)
	{
		const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
		if (!O.IsValid()) continue;
		FRCModelEntry E;
		E.File = O->GetStringField(TEXT("file"));
		E.Name = O->GetStringField(TEXT("name"));
		O->TryGetStringField(TEXT("description"), E.Description);
		const TArray<TSharedPtr<FJsonValue>>* Cats = nullptr;
		if (O->TryGetArrayField(TEXT("categories"), Cats))
		{
			for (const TSharedPtr<FJsonValue>& C : *Cats) E.Categories.Add(C->AsString());
		}
		O->TryGetNumberField(TEXT("spanM"), E.SpanM);
		O->TryGetBoolField(TEXT("hasPower"), E.bHasPower);
		Out.Add(MoveTemp(E));
	}
	return Out;
}

FRCEnvironment* ARCAircraftPawn::Env() const
{
	const ARCGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ARCGameMode>() : nullptr;
	return GM ? GM->GetEnvironment() : nullptr;
}

void ARCAircraftPawn::BeginPlay()
{
	Super::BeginPlay();
	if (ARCGameMode* GM = GetWorld()->GetAuthGameMode<ARCGameMode>()) GM->LoadSavedAircraft(this);
}

void ARCAircraftPawn::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	// read the sticks after the controller has polled them this frame
	if (NewController) AddTickPrerequisiteActor(NewController);
}

bool ARCAircraftPawn::LoadAircraft(const FRCModelEntry& E, int32 ConfigIdx, FString& OutError)
{
	FRCEnvironment* En = Env();
	if (!En)
	{
		OutError = TEXT("No RCGameMode in this level");
		return false;
	}
	const FString Dir = FPaths::ProjectContentDir() / TEXT("CRRCSim/Models");
	auto ReadFile = [&Dir](const std::string& Rel, std::string& Out) {
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *(Dir / FString(UTF8_TO_TCHAR(Rel.c_str()))))) return false;
		Out.assign(reinterpret_cast<const char*>(Bytes.GetData()), static_cast<size_t>(Bytes.Num()));
		return true;
	};
	crrc::XmlErrors().clear();
	TUniquePtr<crrc::AircraftDefinition> NewDef =
		MakeUnique<crrc::AircraftDefinition>(crrc::LoadAircraftDefinition(std::string(TCHAR_TO_UTF8(*E.File)), ConfigIdx, ReadFile));
	if (!NewDef->model || !NewDef->error.empty())
	{
		OutError = FString::Printf(TEXT("%s: %s"), *E.File, UTF8_TO_TCHAR(NewDef->error.c_str()));
		return false;
	}
	if (NewDef->type != "larcsim")
	{
		OutError = FString::Printf(TEXT("%s: flight model type '%s' is not supported"), *E.File, UTF8_TO_TCHAR(NewDef->type.c_str()));
		return false;
	}

	Fdm.Reset();
	Def = MoveTemp(NewDef);
	Fdm = MakeUnique<crrc::LarcsimAirplane>(*Def->model, *Def->config, Def->files, *En);
	if (!crrc::XmlErrors().empty())
	{
		UE_LOG(LogTemp, Warning, TEXT("SkyfieldRC: %s: %s"), *E.File, UTF8_TO_TCHAR(crrc::XmlErrors()[0].c_str()));
	}
	En->OnCrashed = [this](const FString& Info) { Crash(Info); };

	ModelEntry = E;
	CurrentConfig = FMath::Clamp(ConfigIdx, 0, FMath::Max(0, static_cast<int32>(Def->configNames.size()) - 1));
	Configs.Reset();
	for (const std::string& N : Def->configNames) Configs.Add(FString(UTF8_TO_TCHAR(N.c_str())).TrimStartAndEnd());

	// ---- visual spec from the flight model data
	const crrc::LarcsimAirplane& F = *Fdm;
	FRCAircraftSpec S;
	S.Name = E.Name;
	S.Kind = RCKindOf(E);
	S.Span = F.B_ref * crrc::FT_TO_M;
	S.Chord = F.C_ref * crrc::FT_TO_M;
	S.Area = F.S_ref * crrc::FT_TO_M * crrc::FT_TO_M;
	S.PropD = F.power.HasEngine() ? F.power.PropDiameter() : 0.0;
	S.bPusher = S.Kind == ERCAircraftKind::Wing;
	S.bFolding = F.power.PropFolding();
	S.bFlaps = F.flap_lift != 0.0 || F.flap_drag != 0.0;
	S.bAileronDrivesRudder = FMath::Abs(F.Cl_da) < 0.02 && FMath::Abs(F.Cn_da) > 0.02;
	S.Seed = RCNameHash(E.Name);
	if (S.Kind == ERCAircraftKind::Sport || S.Kind == ERCAircraftKind::Biplane)
	{
		// real wheels: the lowest hardpoints (gear legs), not skids or wing tips
		const std::vector<crrc::Wheel>& Ws = F.wheels.wheels;
		double ZLow = -1e9;
		for (const crrc::Wheel& W : Ws) ZLow = FMath::Max(ZLow, W.p[2]);
		for (int32 i = 0; i < static_cast<int32>(Ws.size()); ++i)
		{
			const crrc::Wheel& W = Ws[static_cast<size_t>(i)];
			if (W.p[2] < ZLow - 0.12 * F.B_ref * 0.25) continue;
			if (FMath::Abs(W.p[1]) > 0.3 * F.B_ref) continue;
			FRCGearPoint Gp;
			Gp.WheelIndex = i;
			Gp.Pos = FVector(W.p[0], W.p[1], W.p[2]) * crrc::FT_TO_M;
			if (W.anim >= 0 && W.anim < static_cast<int32>(F.wheels.animations.size()))
			{
				const crrc::Animation& A = F.wheels.animations[static_cast<size_t>(W.anim)];
				Gp.bHinged = true;
				Gp.Hinge0 = FVector(A.hinge[0][0], A.hinge[0][1], A.hinge[0][2]) * crrc::FT_TO_M;
				Gp.Hinge1 = FVector(A.hinge[1][0], A.hinge[1][1], A.hinge[1][2]) * crrc::FT_TO_M;
			}
			S.Wheels.Add(Gp);
		}
	}
	AircraftSpec = S;
	PeakCurrentA = 0; // the motor-load reference starts again for each aircraft

	// ---- launch presets
	Launches.Reset();
	if (const crrc::XNode* L = Def->model->FindChild("launch"))
	{
		for (const std::unique_ptr<crrc::XNode>& P : L->Children)
		{
			FRCLaunchPreset Lp;
			Lp.Name = FString(UTF8_TO_TCHAR(P->GetString("name_en", "default").c_str()));
			Lp.AltitudeFt = P->GetDouble("altitude", 6.0);
			Lp.VelocityRel = P->GetDouble("velocity_rel", 1.0);
			Lp.AngleRad = P->GetDouble("angle", 0.0);
			Launches.Add(Lp);
		}
	}

	BuildVisual();
	ResetFlight();
	return true;
}

// ------------------------------------------------------------------ visuals

UMaterialInstanceDynamic* ARCAircraftPawn::MaterialFor(ERCMat Slot)
{
	if (Materials.Num() != static_cast<int32>(ERCMat::Count))
	{
		Materials.Reset();
		UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, GRCPaintMaterial);
		if (!Parent) Parent = LoadObject<UMaterialInterface>(nullptr, GRCFallbackMaterial);
		UMaterialInterface* Glass = LoadObject<UMaterialInterface>(nullptr, GRCGlassMaterial);
		for (int32 i = 0; i < static_cast<int32>(ERCMat::Count); ++i)
		{
			UMaterialInterface* P = (i == static_cast<int32>(ERCMat::Canopy) && Glass) ? Glass : Parent;
			Materials.Add(UMaterialInstanceDynamic::Create(P, this));
		}
	}
	// colours follow the current aircraft; Scheme: 0 plain, 1 fuselage trim, 2 wing trim (M_RCPaint)
	struct FLook
	{
		FLinearColor Color;
		float Roughness;
		float Metallic;
		float Scheme;
	};
	const FLook Looks[] = {
		{Geometry.Palette[0], 0.28f, 0.f, 1.f},             // Primary: fuselage
		{Geometry.Palette[1], 0.3f, 0.f, 0.f},              // Secondary: control surfaces
		{Geometry.Palette[2], 0.4f, 0.f, 0.f},              // Accent
		{FLinearColor(0.006f, 0.009f, 0.013f), 0.05f, 0.2f, 0.f}, // Canopy (glass material)
		{FLinearColor(0.012f, 0.012f, 0.012f), 0.35f, 0.f, 0.f},  // Prop
		{FLinearColor(0.012f, 0.012f, 0.012f), 0.85f, 0.f, 0.f}, // Tyre
		{FLinearColor(0.7f, 0.7f, 0.7f), 0.2f, 1.f, 0.f},         // Metal
		{Geometry.Palette[0], 0.28f, 0.f, 2.f},             // Wing
		{Geometry.Palette[1], 0.2f, 0.f, 0.f},              // Pilot helmet
	};
	static_assert(UE_ARRAY_COUNT(Looks) == static_cast<int32>(ERCMat::Count), "one look per material slot");
	UMaterialInstanceDynamic* M = Materials[static_cast<int32>(Slot)];
	const FLook& Look = Looks[static_cast<int32>(Slot)];
	M->SetVectorParameterValue(TEXT("Color"), Look.Color);
	M->SetVectorParameterValue(TEXT("TrimColor"), Geometry.Palette[1]);
	M->SetVectorParameterValue(TEXT("AccentColor"), Geometry.Palette[2]);
	M->SetScalarParameterValue(TEXT("Scheme"), Look.Scheme);
	M->SetScalarParameterValue(TEXT("Roughness"), Look.Roughness);
	M->SetScalarParameterValue(TEXT("Metallic"), Look.Metallic);
	return M;
}

UProceduralMeshComponent* ARCAircraftPawn::MakeMeshComponent(const FName& Name, USceneComponent* Parent, const FRCMesh& Mesh, ERCMat Material)
{
	UProceduralMeshComponent* C = NewObject<UProceduralMeshComponent>(this, MakeUniqueObjectName(this, UProceduralMeshComponent::StaticClass(), Name));
	C->SetupAttachment(Parent);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(true);
	if (Mesh.I.Num() > 0)
	{
		TArray<FVector> P, N;
		TArray<FVector2D> UV;
		TArray<int32> Idx;
		RCMeshToUE(Mesh, P, N, UV, Idx);
		C->CreateMeshSection_LinearColor(0, P, Idx, N, UV, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
		C->SetMaterial(0, MaterialFor(Material));
	}
	C->RegisterComponent();
	VisualComponents.Add(C);
	return C;
}

void ARCAircraftPawn::ClearVisual()
{
	ClearDebris();
	for (USceneComponent* C : VisualComponents)
	{
		if (C) C->DestroyComponent();
	}
	VisualComponents.Reset();
	SurfaceComponents.Reset();
	BladeComponents.Reset();
	TyreComponents.Reset();
	StrutComponents.Reset();
	PropHub = nullptr;
	DiscComponent = nullptr;
}

void ARCAircraftPawn::BuildVisual()
{
	ClearVisual();
	Geometry = BuildAircraftGeometry(AircraftSpec);

	// static airframe: one component, one section per part
	UProceduralMeshComponent* Airframe = NewObject<UProceduralMeshComponent>(this, MakeUniqueObjectName(this, UProceduralMeshComponent::StaticClass(), TEXT("Airframe")));
	Airframe->SetupAttachment(Root);
	Airframe->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	for (int32 k = 0; k < Geometry.Parts.Num(); ++k)
	{
		TArray<FVector> P, N;
		TArray<FVector2D> UV;
		TArray<int32> Idx;
		RCMeshToUE(Geometry.Parts[k].Mesh, P, N, UV, Idx);
		Airframe->CreateMeshSection_LinearColor(k, P, Idx, N, UV, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
		Airframe->SetMaterial(k, MaterialFor(Geometry.Parts[k].Material));
	}
	Airframe->RegisterComponent();
	VisualComponents.Add(Airframe);

	// hinged control surfaces: the component sits on the hinge line
	for (const FRCSurface& Sf : Geometry.Surfaces)
	{
		UProceduralMeshComponent* C = MakeMeshComponent(TEXT("Surface"), Root, Sf.Mesh, Sf.Material);
		C->SetRelativeLocation(RCBodyToUE(Sf.Pivot));
		SurfaceComponents.Add(C);
	}

	// propeller
	PropHub = NewObject<USceneComponent>(this, MakeUniqueObjectName(this, USceneComponent::StaticClass(), TEXT("PropHub")));
	PropHub->SetupAttachment(Root);
	PropHub->SetRelativeLocation(RCBodyToUE(Geometry.PropPos));
	PropHub->RegisterComponent();
	VisualComponents.Add(PropHub);
	MakeMeshComponent(TEXT("Spinner"), PropHub, Geometry.Spinner, ERCMat::Metal);
	if (Geometry.PropD > 0)
	{
		for (int32 k = 0; k < 2; ++k) BladeComponents.Add(MakeMeshComponent(TEXT("Blade"), PropHub, Geometry.Blades[k], ERCMat::Prop));
		if (UMaterialInterface* DiscParent = LoadObject<UMaterialInterface>(nullptr, GRCDiscMaterial))
		{
			DiscMaterial = UMaterialInstanceDynamic::Create(DiscParent, this);
			DiscComponent = MakeMeshComponent(TEXT("PropDisc"), PropHub, Geometry.Disc, ERCMat::Prop);
			DiscComponent->SetMaterial(0, DiscMaterial);
			DiscComponent->SetCastShadow(false);
			DiscComponent->SetVisibility(false);
		}
	}

	// landing gear (placed every frame)
	for (const FRCWheelVisual& W : Geometry.Wheels)
	{
		UProceduralMeshComponent* T = MakeMeshComponent(TEXT("Tyre"), Root, Geometry.Tyre, ERCMat::Tyre);
		T->SetRelativeScale3D(FVector(W.Radius));
		TyreComponents.Add(T);
		StrutComponents.Add(MakeMeshComponent(TEXT("Strut"), Root, Geometry.Strut, ERCMat::Metal));
	}
}

// ------------------------------------------------------------------ flight

ERCLaunchMode ARCAircraftPawn::EffectiveLaunch() const
{
	const ARCGameMode* GM = GetWorld()->GetAuthGameMode<ARCGameMode>();
	const ERCLaunchMode L = GM ? GM->LaunchMode : ERCLaunchMode::Auto;
	if (L != ERCLaunchMode::Auto) return L;
	if (GM && GM->Location == ERCLocation::Ridge) return ERCLaunchMode::Hand;
	if (Launches.Num() > 0 && Launches[0].AltitudeFt == 0 &&
	    (AircraftSpec.Kind == ERCAircraftKind::Sport || AircraftSpec.Kind == ERCAircraftKind::Biplane))
		return ERCLaunchMode::Runway;
	return ERCLaunchMode::Hand;
}

void ARCAircraftPawn::ResetFlight()
{
	FRCEnvironment* En = Env();
	const ARCGameMode* GM = GetWorld()->GetAuthGameMode<ARCGameMode>();
	if (!Fdm || !En || !GM) return;
	if (bShowcase)
	{
		PlaceShowcase();
		return;
	}
	ClearDebris();
	TestVelocity = FVector::ZeroVector;
	bHavePreImpact = false;
	const FRCLaunchPreset Preset = Launches.Num() > 0 ? Launches[0] : FRCLaunchPreset();
	const ERCLaunchMode Mode = EffectiveLaunch();
	const bool bRidge = GM->Location == ERCLocation::Ridge;
	const FVector Pilot = GM->PilotEyeNEU();
	double Psi = FMath::DegreesToRadians(static_cast<double>(GM->WindDirection)); // head into wind (CRRCSim)
	double Theta = 0, RelVel = 1, N = 0, E = 0, Agl = 0;
	bool bOnGround = false;
	if (Mode == ERCLaunchMode::Runway && !bRidge)
	{
		const bool bEast = FMath::Sin(Psi) > 0; // wind from the east half -> take off eastwards
		Psi = bEast ? UE_DOUBLE_PI / 2 : 3 * UE_DOUBLE_PI / 2;
		N = 0;
		E = (bEast ? -1.0 : 1.0) * (RCWorld::RunwayLength / 2 - 14);
		bOnGround = true;
		RelVel = 0;
		Theta = Preset.AltitudeFt == 0 ? Preset.AngleRad : 0;
	}
	else if (Mode == ERCLaunchMode::Air)
	{
		// out over the field (airfield) or out over the valley (ridge)
		N = Pilot.X + (bRidge ? -90.0 : 90.0);
		E = Pilot.Y + 10.0;
		Agl = 55;
	}
	else
	{
		// hand launch just in front of the pilot
		N = Pilot.X + (bRidge ? -4.0 : 2.5);
		E = Pilot.Y + 1.5;
		Agl = FMath::Max(1.8, (Preset.AltitudeFt != 0 ? Preset.AltitudeFt : 6.0) * crrc::FT_TO_M);
		RelVel = Preset.VelocityRel != 0 ? Preset.VelocityRel : 1.0;
		Theta = 0.05;
	}
	const double GroundM = En->GroundHeightM(N, E);
	double DownCG;
	if (bOnGround)
	{
		const crrc::M3 L2B = crrc::EulerToLocalToBody(0, Theta, Psi);
		const double Lowest = Fdm->wheels.LowestPoint(L2B, crrc::SimInputs()); // ft below the CG
		DownCG = -(GroundM * crrc::M_TO_FT) - Lowest - 0.02;
	}
	else
	{
		DownCG = -(GroundM + Agl) * crrc::M_TO_FT;
	}
	crrc::LaunchState S;
	S.relVel = RelVel;
	S.theta = Theta;
	S.psi = Psi;
	S.pos = crrc::V3(N * crrc::M_TO_FT, E * crrc::M_TO_FT, DownCG);
	Fdm->InitState(S);
	Retract = RetractTarget = 0;
	Accumulator = 0;
	CrashText.Reset();
	FlightState = ERCFlightState::Flying;
	bSkipObstacleCheck = true;
	UpdateVisual(0.f);
}

void ARCAircraftPawn::SetShowcase(bool bOn)
{
	if (bOn == bShowcase) return;
	bShowcase = bOn;
	ResetFlight(); // the showcase spot, or back to the launch point
}

void ARCAircraftPawn::PlaceShowcase()
{
	FRCEnvironment* En = Env();
	if (!Fdm || !En) return;
	ClearDebris();
	TestVelocity = FVector::ZeroVector;
	bHavePreImpact = false;
	// parked on the runway in front of the pilot, on its wheels (or its belly / skid)
	const double N = 0.0, E = 0.0;
	const double Psi = FMath::DegreesToRadians(250.0);
	const FRCLaunchPreset Preset = Launches.Num() > 0 ? Launches[0] : FRCLaunchPreset();
	const double Theta = Preset.AltitudeFt == 0 ? Preset.AngleRad : 0.0; // tail draggers sit on the tail wheel
	const crrc::M3 L2B = crrc::EulerToLocalToBody(0, Theta, Psi);
	const double Lowest = Fdm->wheels.LowestPoint(L2B, crrc::SimInputs()); // ft below the CG
	crrc::LaunchState S;
	S.relVel = 0;
	S.theta = Theta;
	S.psi = Psi;
	S.pos = crrc::V3(N * crrc::M_TO_FT, E * crrc::M_TO_FT, -(En->GroundHeightM(N, E) * crrc::M_TO_FT) - Lowest - 0.02);
	Fdm->InitState(S);
	Retract = RetractTarget = 0;
	Accumulator = 0;
	CrashText.Reset();
	FlightState = ERCFlightState::Flying;
	bSkipObstacleCheck = true;
	UpdateVisual(0.f);
}

double ARCAircraftPawn::MassKg() const { return Fdm ? Fdm->Mass * 14.5939029 : 0.0; } // slug -> kg

namespace
{
/** Airframe regions used by the crash damage. */
enum ERCRegion : int32
{
	RBody = 0,
	RTail = 1,
	RLeft = 2,
	RRight = 3
};
} // namespace

int32 ARCAircraftPawn::RegionOfBody(const FVector& C) const
{
	const double RootCut = FMath::Clamp(AircraftSpec.Span * 0.07, 0.06, 0.3);
	const bool bHasTail = AircraftSpec.Kind != ERCAircraftKind::Wing && Geometry.TailPoint.X < -0.2;
	if (bHasTail && C.X < Geometry.TailPoint.X * 0.55) return RTail;
	if (FMath::Abs(C.Y) <= RootCut) return RBody;
	return C.Y < 0 ? RLeft : RRight;
}

FVector ARCAircraftPawn::PointVelocityUE(const FVector& BodyM) const
{
	if (!TestVelocity.IsZero()) return TestVelocity;
	if (!Fdm) return FVector::ZeroVector;
	// Velocity of a point of the airframe: the CG's plus the rotation's (omega x r), body -> NED.
	// Taken from the start of the frame: a crash is reported inside the flight model's sub-steps,
	// after the ground spring has already kicked the model (that rebound read 220 m/s once).
	const crrc::V3& Vel = bHavePreImpact ? PreVLocal : Fdm->vLocal;
	crrc::V3 W = bHavePreImpact ? PreOmega : Fdm->omega;
	const double WMag = std::sqrt(W[0] * W[0] + W[1] * W[1] + W[2] * W[2]);
	if (WMag > 25.0) W = W * (25.0 / WMag); // no model really rotates faster than ~4 turns a second
	const crrc::M3& L2B = bHavePreImpact ? PreL2B : Fdm->L2B;
	const crrc::V3 R(BodyM.X * crrc::M_TO_FT, BodyM.Y * crrc::M_TO_FT, BodyM.Z * crrc::M_TO_FT);
	return RCNedFtToUE(L2B.MulT(crrc::Cross(W, R)) + Vel);
}

FVector ARCAircraftPawn::GroundNormalUE(const FVector& WorldPos) const
{
	const FRCEnvironment* En = Env();
	if (!En) return FVector::UpVector;
	const double N = WorldPos.X * 0.01, E = WorldPos.Y * 0.01, D = 1.5;
	const double DN = (En->GroundHeightM(N + D, E) - En->GroundHeightM(N - D, E)) / (2.0 * D);
	const double DE = (En->GroundHeightM(N, E + D) - En->GroundHeightM(N, E - D)) / (2.0 * D);
	return FVector(-DN, -DE, 1.0).GetSafeNormal();
}

void ARCAircraftPawn::Crash(const FString& Info, const FVector& ImpactBody, const FVector& SurfaceNormal)
{
	if (FlightState != ERCFlightState::Flying || !Fdm) return;
	const bool bCanBreak = !Info.Contains(TEXT("valley")) && !Info.Contains(TEXT("numerical"));
	const bool bObstacle = !SurfaceNormal.ContainsNaN(); // trees and buildings pass their surface normal

	// where on the plane it hit: the overloaded hardpoint (ground) or the traced point (obstacles)
	FVector Hit = ImpactBody;
	int32 HitWheel = INDEX_NONE;
	if (Hit.ContainsNaN() && Info.Contains(TEXT("hardpoint")))
	{
		const FString Num = Info.RightChop(Info.Find(TEXT("hardpoint")) + 9).TrimStart();
		const int32 Hardpoint = FCString::Atoi(*Num);
		for (int32 i = 0; i < static_cast<int32>(Fdm->wheels.wheels.size()); ++i)
		{
			const crrc::Wheel& W = Fdm->wheels.wheels[static_cast<size_t>(i)];
			if (W.id != Hardpoint) continue;
			const crrc::V3 P = Fdm->wheels.WheelPos(W, Inputs);
			Hit = FVector(P[0], P[1], P[2]) * crrc::FT_TO_M;
			for (int32 v = 0; v < Geometry.Wheels.Num(); ++v)
				if (Geometry.Wheels[v].Gear.WheelIndex == i) HitWheel = v;
		}
	}
	if (Hit.ContainsNaN()) Hit = FVector(Geometry.PropPos.X, 0, 0);

	// What breaks things is how fast that point is driven INTO the surface. Sliding along it - a
	// wingtip scraping the runway at take-off speed - does far less, so it counts only 15 %.
	const FVector HitWorld = GetActorTransform().TransformPosition(RCBodyToUE(Hit));
	const FVector N = bObstacle ? SurfaceNormal.GetSafeNormal() : GroundNormalUE(HitWorld);
	const FVector Vp = PointVelocityUE(Hit) * 0.01; // m/s, includes the roll / pitch / yaw rates
	const double Vdot = FVector::DotProduct(Vp, N);
	const double Vn = FMath::Max(0.0, -Vdot);
	const double Vt = (Vp - N * Vdot).Size();
	const double SPoint = FMath::Sqrt(Vn * Vn + FMath::Square(0.15 * Vt));
	const int32 Region = HitWheel != INDEX_NONE ? static_cast<int32>(RBody) : RegionOfBody(Hit);
	// a blow far out on a wing is cushioned by the wing (it breaks first); at the fuselage it is not
	const double Half = AircraftSpec.Span * 0.5;
	const double RootCut = FMath::Clamp(AircraftSpec.Span * 0.07, 0.06, 0.3);
	// the landing gear cushions a hard landing the same way: the leg gives (and rips off) first
	const double Outboard = HitWheel != INDEX_NONE                ? 0.5
	                        : (Region == RLeft || Region == RRight) ? FMath::Clamp((FMath::Abs(Hit.Y) - RootCut) / FMath::Max(Half - RootCut, 0.01), 0.0, 1.0)
	                        : Region == RTail                       ? 0.4
	                                                                : 0.0;
	const double SGlobal = SPoint * (1.0 - 0.7 * Outboard);
	const bool bPropStrike = !bObstacle && Region == RBody && HitWheel == INDEX_NONE && Hit.X > 0.0 && Geometry.PropD > 0 && PropRpm() > 600.0;

	// a light touch on the ground is a scrape, not a crash: fly on
	if (bCanBreak && !bObstacle && SPoint < 2.5 && !bPropStrike)
	{
		const double Now = GetWorld()->GetTimeSeconds();
		if (EngineSound && Vn > 0.4 && Now - LastScrapeTime > 0.35)
		{
			EngineSound->Params.CrashLevel = 0.12f;
			EngineSound->Params.CrashCount.fetch_add(1);
			LastScrapeTime = Now;
		}
		return;
	}

	FlightState = ERCFlightState::Crashed;
	CrashTime = 0;
	if (EngineSound)
	{
		EngineSound->Params.CrashLevel = static_cast<float>(FMath::Clamp(FMath::Max(SPoint, SGlobal) / 10.0, 0.2, 1.6));
		EngineSound->Params.CrashCount.fetch_add(1);
	}
	if (!bCanBreak)
	{
		CrashText = Info;
		return;
	}

	ERCDamage Level = ERCDamage::Bump;
	if (SGlobal >= 20.0) Level = ERCDamage::Destroyed;
	else if (SGlobal >= 13.0) Level = ERCDamage::Wrecked;
	else if (SGlobal >= 7.0) Level = ERCDamage::Broken;
	else if (SPoint >= 2.5 || bPropStrike) Level = ERCDamage::Damaged;

	// HUD: which part hit what, how fast, and what broke
	const TCHAR* Part = HitWheel != INDEX_NONE ? TEXT("A wheel")
	                    : Region == RTail      ? TEXT("The tail")
	                    : Region == RLeft      ? (Outboard > 0.6 ? TEXT("The left wingtip") : TEXT("The left wing"))
	                    : Region == RRight     ? (Outboard > 0.6 ? TEXT("The right wingtip") : TEXT("The right wing"))
	                    : Hit.X > 0.0          ? TEXT("The nose")
	                                           : TEXT("The belly");
	const TCHAR* What = Info.Contains(TEXT("building")) ? TEXT("hit a building")
	                    : Info.Contains(TEXT("tree"))   ? TEXT("hit a tree")
	                    : bObstacle                     ? TEXT("hit an obstacle")
	                                                    : TEXT("hit the ground");
	const TCHAR* Damage = TEXT("no damage");
	switch (Level)
	{
	case ERCDamage::Damaged:
		Damage = HitWheel != INDEX_NONE ? TEXT("lost the wheel")
		         : Region == RTail      ? TEXT("broke the tail off")
		         : Region == RLeft      ? TEXT("lost the left wing")
		         : Region == RRight     ? TEXT("lost the right wing")
		                                : TEXT("broke the propeller");
		break;
	case ERCDamage::Broken: Damage = TEXT("broke apart"); break;
	case ERCDamage::Wrecked: Damage = TEXT("wrecked"); break;
	case ERCDamage::Destroyed: Damage = TEXT("destroyed"); break;
	default: break;
	}
	CrashText = FString::Printf(TEXT("%s %s at %.0f km/h - %s"), Part, What, Vp.Size() * 3.6, Damage);
	UE_LOG(LogTemp, Display, TEXT("RCCrash: %s | into the surface %.1f m/s, along %.1f m/s, at the point %.1f, airframe %.1f (%s)"), *CrashText,
	       Vn, Vt, SPoint, SGlobal, *Info);
	if (Level != ERCDamage::Bump) BreakApart(Level, Hit, HitWheel, Region, N, bObstacle);
}

void ARCAircraftPawn::BreakApart(ERCDamage Level, const FVector& HitBody, int32 HitWheel, int32 HitRegion, const FVector& N, bool bObstacle)
{
	if (bBroken || Geometry.Parts.Num() == 0) return;
	bBroken = true;
	FRandomStream Rng(FPlatformTime::Cycles());
	const double HalfSpan = AircraftSpec.Span * 0.5;
	const double Cell = FMath::Max(AircraftSpec.Span / 6.0, 0.15);
	const bool bLocal = Level == ERCDamage::Damaged;
	const bool bWingLost = bLocal && HitWheel == INDEX_NONE && (HitRegion == RLeft || HitRegion == RRight);
	const bool bTailLost = bLocal && HitWheel == INDEX_NONE && HitRegion == RTail;

	// piece key of a triangle centroid; key 0 is the main piece the cameras follow
	auto PieceOf = [&](const FVector& C) -> int32
	{
		const int32 R = RegionOfBody(C);
		switch (Level)
		{
		case ERCDamage::Damaged:
			return ((bWingLost || bTailLost) && R == HitRegion) ? 1 : 0; // just the part that hit
		case ERCDamage::Broken:
			return R; // body, tail, left wing, right wing
		case ERCDamage::Wrecked:
			return R + ((R == RLeft || R == RRight) && FMath::Abs(C.Y) > HalfSpan * 0.5 ? 10 : 0); // wings snap at mid-span
		default:
		{
			const int32 I = FMath::FloorToInt32(C.X / Cell), J = FMath::FloorToInt32(C.Y / Cell), K = FMath::FloorToInt32(C.Z / Cell);
			if (I == 0 && J == 0 && K == 0) return 0;
			return 1 + ((I + 64) * 128 + (J + 64)) * 8 + (K + 4);
		}
		}
	};

	TMap<int32, TArray<FRCPart>> Pieces;
	auto AddSplit = [&](const FRCMesh& Mesh, const FVector& Offset, ERCMat Mat)
	{
		TMap<int32, FRCPart> Split;
		TMap<int32, TMap<int32, int32>> Remaps;
		for (int32 t = 0; t + 2 < Mesh.I.Num(); t += 3)
		{
			const FVector C = (Mesh.P[Mesh.I[t]] + Mesh.P[Mesh.I[t + 1]] + Mesh.P[Mesh.I[t + 2]]) / 3.0 + Offset;
			const int32 Key = PieceOf(C);
			FRCPart& Part = Split.FindOrAdd(Key);
			Part.Material = Mat;
			TMap<int32, int32>& Remap = Remaps.FindOrAdd(Key);
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 Old = Mesh.I[t + k];
				int32* New = Remap.Find(Old);
				if (!New)
				{
					New = &Remap.Add(Old, Part.Mesh.P.Num());
					Part.Mesh.P.Add(Mesh.P[Old] + Offset);
					Part.Mesh.UV.Add(Mesh.UV.IsValidIndex(Old) ? Mesh.UV[Old] : FVector2D::ZeroVector);
				}
				Part.Mesh.I.Add(*New);
			}
		}
		for (TPair<int32, FRCPart>& KV : Split) Pieces.FindOrAdd(KV.Key).Add(MoveTemp(KV.Value));
	};
	for (const FRCPart& Part : Geometry.Parts) AddSplit(Part.Mesh, FVector::ZeroVector, Part.Material);
	for (const FRCSurface& Sf : Geometry.Surfaces) AddSplit(Sf.Mesh, Sf.Pivot, Sf.Material);

	// propeller (spinner + blades): breaks on a nose / belly strike and in every global break-up
	TArray<FRCPart> Prop;
	{
		FRCPart Spinner;
		Spinner.Mesh = Geometry.Spinner;
		Spinner.Mesh.Translate(Geometry.PropPos);
		Spinner.Material = ERCMat::Metal;
		if (Spinner.Mesh.I.Num() > 0) Prop.Add(Spinner);
		if (Geometry.PropD > 0)
		{
			for (int32 k = 0; k < 2; ++k)
			{
				FRCPart Blade;
				Blade.Mesh = Geometry.Blades[k];
				Blade.Mesh.Translate(Geometry.PropPos);
				Blade.Material = ERCMat::Prop;
				Prop.Add(Blade);
			}
		}
	}
	const bool bPropOff = !bLocal || (HitRegion == RBody && HitWheel == INDEX_NONE);
	if (!bPropOff) Pieces.FindOrAdd(0).Append(Prop);

	// wheels: the one that hit when only damaged; all of them in a global break-up
	TArray<TPair<FRCPart, FVector>> LooseWheels;
	if (Fdm)
	{
		for (int32 v = 0; v < Geometry.Wheels.Num(); ++v)
		{
			const FRCWheelVisual& W = Geometry.Wheels[v];
			const crrc::Wheel& Wh = Fdm->wheels.wheels[static_cast<size_t>(W.Gear.WheelIndex)];
			const crrc::V3 P = Fdm->wheels.WheelPos(Wh, Inputs);
			const FVector C = FVector(P[0], P[1], P[2]) * crrc::FT_TO_M + FVector(0, 0, -W.Radius);
			FRCPart Tyre;
			Tyre.Mesh = Geometry.Tyre;
			Tyre.Mesh.Scale(FVector(W.Radius));
			Tyre.Mesh.Translate(C);
			Tyre.Material = ERCMat::Tyre;
			if (!bLocal || v == HitWheel) LooseWheels.Add({Tyre, C});
			else Pieces.FindOrAdd(0).Add(Tyre);
		}
	}

	// Motion: every piece keeps the velocity its own point of the airframe had (CG motion plus
	// rotation) - no outward burst. Where a piece is driven into the surface, that part of its
	// velocity bounces back weakly (restitution) and some of the sliding speed is lost.
	const FTransform Body = GetActorTransform();
	const FVector Fwd = Body.GetUnitAxis(EAxis::X);
	const FVector Axle = Body.GetUnitAxis(EAxis::Y);
	const bool bOnGround = HeightAglM() < 1.0;
	auto Respond = [&](const FVector& V, double E, double KeepT)
	{
		const double Vd = FVector::DotProduct(V, N);
		const FVector VnVec = N * Vd;
		return (V - VnVec) * KeepT + (Vd < 0.0 ? -VnVec * E : VnVec);
	};
	auto Tumble = [&](const FVector& V, double Rate) // roll over forwards along the sliding direction
	{
		FVector Tang = V - N * FVector::DotProduct(V, N);
		const FVector Axis = FVector::CrossProduct(N, Tang.GetSafeNormal());
		return Axis * Rate;
	};
	const double Keep = Level == ERCDamage::Broken ? 0.75 : Level == ERCDamage::Wrecked ? 0.65 : 0.55;
	const double SepMin = Level == ERCDamage::Broken ? 30.0 : Level == ERCDamage::Wrecked ? 60.0 : 100.0; // cm/s
	const double SepMax = Level == ERCDamage::Broken ? 100.0 : Level == ERCDamage::Wrecked ? 180.0 : 300.0;
	const double SpinMul = Level == ERCDamage::Destroyed ? 1.6 : Level == ERCDamage::Wrecked ? 1.3 : 1.0;
	const double LostSide = HitRegion == RLeft ? -1.0 : 1.0;

	TArray<int32> Keys;
	Pieces.GetKeys(Keys);
	Keys.Sort();
	for (const int32 Key : Keys)
	{
		const TArray<FRCPart>& Sections = Pieces[Key];
		FBox Box(ForceInit);
		for (const FRCPart& S : Sections)
			for (const FVector& V : S.Mesh.P) Box += V;
		if (!Box.IsValid) continue;
		const FVector Centre = Box.GetCenter();
		const FVector V0 = PointVelocityUE(Centre);
		FVector Vel, Spin;
		double Friction = 0.6;
		if (bLocal && Key == 0)
		{
			// the rest of the plane carries on: on the ground it skids and yaws towards a lost wing
			// (ground loop); in the air (a tree clipped) it rolls and spirals towards it
			Vel = bObstacle ? V0 * 0.85 : V0;
			const double Tang = (V0 - N * FVector::DotProduct(V0, N)).Size() * 0.01;
			Spin = bWingLost ? FVector::UpVector * (LostSide * FMath::Clamp(Tang / AircraftSpec.Span * 0.5, 0.5, 3.0)) +
			                       Fwd * (LostSide * (bOnGround ? 0.3 : 3.5))
			                 : Rng.VRand() * 0.3;
			Friction = 0.3; // mostly on its wheels / belly
		}
		else if (bLocal)
		{
			// the part that hit: digs in, tumbles and stays behind (or drops off the obstacle)
			Vel = bObstacle ? V0 * 0.15 + N * 100.0 : Respond(V0, 0.25, 0.45);
			Spin = (bObstacle ? Rng.VRand() * Rng.FRandRange(3.0, 8.0) : Tumble(V0, Rng.FRandRange(3.0, 9.0))) + Rng.VRand() * 1.5;
		}
		else
		{
			Vel = bObstacle ? V0 * 0.25 + N * 100.0 : Respond(V0, 0.15, Keep);
			FVector Sep = Rng.VRand();
			Sep.Z = FMath::Abs(Sep.Z) * 0.6;
			Vel += Sep.GetSafeNormal() * Rng.FRandRange(SepMin, SepMax) * (Key == 0 ? 0.5 : 1.0);
			Spin = Rng.VRand() * Rng.FRandRange(1.5, 6.0) * SpinMul;
		}
		AddDebrisPiece(Sections, Centre, Vel, Spin, Friction);
	}
	if (bPropOff && Prop.Num() > 0)
	{
		// the prop flies on, still turning
		const FVector V0 = PointVelocityUE(Geometry.PropPos);
		FVector Vel = bObstacle ? V0 * 0.2 + N * 100.0 : Respond(V0, 0.2, 0.6);
		Vel += FVector::UpVector * 80.0 + Rng.VRand() * 60.0;
		AddDebrisPiece(Prop, Geometry.PropPos, Vel, Fwd * 25.0 + Rng.VRand() * 2.0, 0.5);
	}
	for (const TPair<FRCPart, FVector>& W : LooseWheels)
	{
		// a wheel rolls away along the ground
		const FVector V0 = PointVelocityUE(W.Value);
		const FVector Vel = bObstacle ? V0 * 0.3 : Respond(V0, 0.2, 0.85);
		const double Radius = FMath::Max(0.02, (W.Key.Mesh.P.Num() > 0 ? FBox(W.Key.Mesh.P).GetExtent().Z : 0.03));
		const double Roll = FMath::Min(50.0, (Vel - N * FVector::DotProduct(Vel, N)).Size() * 0.01 / Radius);
		AddDebrisPiece({W.Key}, W.Value, Vel, Axle * Roll + Rng.VRand() * 1.0, 0.15);
	}

	// the intact model disappears; UpdateVisual leaves it hidden until the reset
	for (USceneComponent* C : VisualComponents)
		if (C) C->SetVisibility(false, true);
}

void ARCAircraftPawn::AddDebrisPiece(const TArray<FRCPart>& Sections, const FVector& BodyCentre, const FVector& VelUE, const FVector& Spin,
                                     double Friction)
{
	UProceduralMeshComponent* C = NewObject<UProceduralMeshComponent>(this, MakeUniqueObjectName(this, UProceduralMeshComponent::StaticClass(), TEXT("Debris")));
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(true);
	FRCDebrisPiece D;
	D.Lo = FVector(1e9);
	D.Hi = FVector(-1e9);
	for (int32 s = 0; s < Sections.Num(); ++s)
	{
		FRCMesh M = Sections[s].Mesh;
		M.Translate(-BodyCentre); // rotate about the piece's own centre
		TArray<FVector> P, Nrm;
		TArray<FVector2D> UV;
		TArray<int32> Idx;
		RCMeshToUE(M, P, Nrm, UV, Idx);
		for (const FVector& V : P)
		{
			D.Lo = D.Lo.ComponentMin(V);
			D.Hi = D.Hi.ComponentMax(V);
		}
		C->CreateMeshSection_LinearColor(s, P, Idx, Nrm, UV, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
		C->SetMaterial(s, MaterialFor(Sections[s].Material));
	}
	C->RegisterComponent();
	const FTransform Body = GetActorTransform();
	C->SetWorldLocationAndRotation(Body.TransformPosition(RCBodyToUE(BodyCentre)), Body.GetRotation());
	DebrisComponents.Add(C);
	D.C = C;
	D.Vel = VelUE;
	D.Spin = Spin;
	D.Friction = Friction;
	Debris.Add(D);
}

void ARCAircraftPawn::UpdateDebris(float Dt)
{
	const FRCEnvironment* En = Env();
	if (!En || Debris.Num() == 0 || Dt <= 0.f) return;
	constexpr double G = 981.0; // cm/s^2
	for (FRCDebrisPiece& D : Debris)
	{
		if (D.bRest || !D.C) continue;
		D.Vel.Z -= G * Dt;
		D.Vel *= 1.0 - 0.15 * Dt; // light air drag
		FVector Pos = D.C->GetComponentLocation() + D.Vel * Dt;
		FQuat Rot = D.C->GetComponentQuat();
		const double Rate = D.Spin.Size();
		if (Rate > 1e-3) Rot = FQuat(D.Spin / Rate, Rate * Dt) * Rot;
		Rot.Normalize();

		// lowest corner of the piece's box against the terrain
		double Lowest = 1e9;
		for (int32 k = 0; k < 8; ++k)
		{
			const FVector Corner((k & 1) ? D.Hi.X : D.Lo.X, (k & 2) ? D.Hi.Y : D.Lo.Y, (k & 4) ? D.Hi.Z : D.Lo.Z);
			Lowest = FMath::Min(Lowest, Rot.RotateVector(Corner).Z);
		}
		const double Ground = En->GroundHeightM(Pos.X * 0.01, Pos.Y * 0.01) * 100.0;
		if (Pos.Z + Lowest < Ground)
		{
			Pos.Z = Ground - Lowest;
			if (D.Vel.Z < 0) D.Vel.Z = -D.Vel.Z * 0.25; // small bounce
			// sliding friction (Coulomb): slows by mu * g while it touches
			FVector2D Vh(D.Vel.X, D.Vel.Y);
			const double Sp = Vh.Size(), Dec = D.Friction * G * Dt;
			Vh = Sp > Dec ? Vh * ((Sp - Dec) / Sp) : FVector2D::ZeroVector;
			D.Vel.X = Vh.X;
			D.Vel.Y = Vh.Y;
			D.Spin *= FMath::Exp(-3.0 * Dt);
			// gravity topples a piece onto its flattest side (a wing lies flat, a fuselage on its
			// side) instead of leaving it balanced on a corner
			const FVector Ext = D.Hi - D.Lo;
			const FVector LocalAxis = Ext.X <= Ext.Y && Ext.X <= Ext.Z ? FVector::XAxisVector
			                          : Ext.Y <= Ext.Z               ? FVector::YAxisVector
			                                                         : FVector::ZAxisVector;
			FVector WorldAxis = Rot.RotateVector(LocalAxis);
			if (WorldAxis.Z < 0) WorldAxis = -WorldAxis;
			const FQuat Flat = FQuat::FindBetweenNormals(WorldAxis, FVector::UpVector) * Rot;
			Rot = FQuat::Slerp(Rot, Flat, 1.0 - FMath::Exp(-4.0 * Dt));
			Rot.Normalize();
			if (D.Vel.Size() < 30.0 && D.Spin.Size() < 0.6 && WorldAxis.Z > 0.97)
			{
				D.bRest = true;
				D.Vel = D.Spin = FVector::ZeroVector;
			}
		}
		D.C->SetWorldLocationAndRotation(Pos, Rot);
	}
}

void ARCAircraftPawn::ClearDebris()
{
	for (UProceduralMeshComponent* C : DebrisComponents)
		if (C) C->DestroyComponent();
	DebrisComponents.Reset();
	Debris.Reset();
	if (bBroken)
	{
		for (USceneComponent* C : VisualComponents)
			if (C) C->SetVisibility(true, true);
		if (DiscComponent) DiscComponent->SetVisibility(false);
	}
	bBroken = false;
}

crrc::SimInputs ARCAircraftPawn::MakeSimInputs() const
{
	FRCSticks St;
	if (const ARCPlayerController* PC = Cast<ARCPlayerController>(GetController())) St = PC->Input.Sticks;
	float Roll = St.Roll;
	if (AircraftSpec.bAileronDrivesRudder) Roll = FMath::Clamp(St.Roll + St.Yaw, -1.f, 1.f);
	crrc::SimInputs In;
	In.aileron = Roll * 0.5;
	In.elevator = -St.Pitch * 0.5;
	In.rudder = -St.Yaw * 0.5;
	In.throttle = St.Throttle;
	In.flap = St.Flap;
	In.spoiler = St.Spoiler;
	In.retract = Retract;
	In.pitch = 1;
	return In;
}

void ARCAircraftPawn::Simulate(float Dt)
{
	Retract += FMath::Clamp(RetractTarget - Retract, -Dt * 0.5, Dt * 0.5);
	Inputs = MakeSimInputs();
	Accumulator += Dt;
	const int32 Steps = FMath::Min(80, FMath::FloorToInt32(Accumulator / GRCFdmStep));
	Accumulator -= Steps * GRCFdmStep;
	// motion before this frame's steps: what a crash during them is judged on
	PreVLocal = Fdm->vLocal;
	PreOmega = Fdm->omega;
	PreL2B = Fdm->L2B;
	bHavePreImpact = true;
	if (Steps > 0) Fdm->Update(Inputs, GRCFdmStep, Steps);
}

FTransform ARCAircraftPawn::FdmTransform() const
{
	// body axes in NED are the rows of L2B; Unreal = mirror z of both frames
	const crrc::M3& M = Fdm->L2B;
	const FVector X(M.v[0][0], M.v[0][1], -M.v[0][2]);
	const FVector Y(M.v[1][0], M.v[1][1], -M.v[1][2]);
	const FVector Z(-M.v[2][0], -M.v[2][1], M.v[2][2]);
	const FQuat Q(FMatrix(X, Y, Z, FVector::ZeroVector));
	return FTransform(Q.GetNormalized(), RCNedFtToUE(Fdm->pos));
}

void ARCAircraftPawn::CheckObstacles(const FTransform& Prev, const FTransform& Cur)
{
	if (bSkipObstacleCheck)
	{
		bSkipObstacleCheck = false;
		return;
	}
	const double HalfSpan = AircraftSpec.Span * 0.5;
	const FVector Points[] = {FVector::ZeroVector, FVector(0, HalfSpan, 0), FVector(0, -HalfSpan, 0), FVector(AircraftSpec.Span * 0.3, 0, 0)};
	FCollisionQueryParams Params(SCENE_QUERY_STAT(RCObstacle), false, this);
	const FCollisionObjectQueryParams Objects(FCollisionObjectQueryParams::AllStaticObjects);
	for (const FVector& B : Points)
	{
		const FVector A = Prev.TransformPosition(RCBodyToUE(B));
		const FVector C = Cur.TransformPosition(RCBodyToUE(B));
		if (FVector::DistSquared(A, C) < 1.0) continue;
		TArray<FHitResult> Hits;
		GetWorld()->LineTraceMultiByObjectType(Hits, A, C, Objects, Params);
		for (const FHitResult& H : Hits)
		{
			const AActor* Hit = H.GetActor();
			// the ground is handled by the flight model's gear
			if (!Hit || Hit->IsA<ALandscapeProxy>() || Hit->ActorHasTag(TEXT("RCIgnore"))) continue;
			Crash(Hit->ActorHasTag(TEXT("RCBuilding")) ? TEXT("hit a building")
			      : Cast<UInstancedStaticMeshComponent>(H.GetComponent()) ? TEXT("hit a tree") : TEXT("hit an obstacle"),
			      B, H.ImpactNormal);
			return;
		}
	}
}

void ARCAircraftPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Fdm) return;
	const float Dt = FMath::Min(DeltaSeconds, 0.1f);
	const bool bFrozen = bPaused || bShowcase;
	if (!bFrozen)
	{
		const FTransform Prev = GetActorTransform();
		if (!bBroken) Simulate(Dt); // after a break-up the wreck is debris, not a flying model
		if (FlightState == ERCFlightState::Flying)
		{
			CheckObstacles(Prev, FdmTransform());
			const double N = Fdm->pos[0] * crrc::FT_TO_M, E = Fdm->pos[1] * crrc::FT_TO_M;
			if (FMath::Abs(N) > RCWorld::WorldHalf || FMath::Abs(E) > RCWorld::WorldHalf) Crash(TEXT("flew out of the valley"));
		}
		else
		{
			CrashTime += Dt;
			UpdateDebris(Dt);
			// a broken model gets longer, so the pieces can be seen landing
			if (bAutoReset && CrashTime > (bBroken ? 4.5 : 2.5)) ResetFlight();
		}
	}
	UpdateVisual(bFrozen ? 0.f : Dt);
	UpdateSound(Dt);
}

void ARCAircraftPawn::UpdateVisual(float Dt)
{
	if (!Fdm) return;
	if (bBroken)
	{
		// the pieces are debris now and the intact model stays hidden until the reset; the
		// cameras follow the fuselage (the first piece), keeping the heading of the crash
		if (Debris.Num() > 0 && Debris[0].C) SetActorLocation(Debris[0].C->GetComponentLocation());
		return;
	}
	const FTransform T = FdmTransform();
	SetActorLocationAndRotation(T.GetLocation(), T.GetRotation());
	const crrc::SimInputs& In = Inputs;

	for (int32 i = 0; i < SurfaceComponents.Num() && i < Geometry.Surfaces.Num(); ++i)
	{
		const FRCSurface& Sf = Geometry.Surfaces[i];
		SurfaceComponents[i]->SetRelativeRotation(RCBodyRotationToUE(Sf.Axis, RCSurfaceAngle(Sf, In, AircraftSpec.bAileronDrivesRudder)));
	}

	// propeller: slow the drawn rotation down when the blur disc takes over
	if (PropHub)
	{
		const double PropRps = Fdm->power.propFreq;
		const double Rpm = FMath::Abs(PropRps) * 60.0;
		PropAngle = FMath::Fmod(PropAngle + PropRps * 2.0 * UE_DOUBLE_PI * Dt * (Rpm > 1200 ? 0.13 : 1.0), 2.0 * UE_DOUBLE_PI);
		PropHub->SetRelativeRotation(RCBodyRotationToUE(FVector(1, 0, 0), PropAngle * (AircraftSpec.bPusher ? -1.0 : 1.0)));
		const bool bBlur = Rpm > 900 && DiscComponent;
		if (DiscComponent)
		{
			DiscComponent->SetVisibility(bBlur);
			if (bBlur && DiscMaterial) DiscMaterial->SetScalarParameterValue(TEXT("Opacity"), static_cast<float>(FMath::Min(1.0, (Rpm - 900) / 2500)));
		}
		const double Fold = AircraftSpec.bFolding && Fdm->power.PropFolded() ? 1.35 : 0.0;
		for (int32 k = 0; k < BladeComponents.Num(); ++k)
		{
			BladeComponents[k]->SetVisibility(!bBlur || Rpm < 2500);
			// fold the blade tips aft about the hub's z axis
			BladeComponents[k]->SetRelativeRotation(RCBodyRotationToUE(FVector(0, 0, 1), (k == 0 ? 1.0 : -1.0) * Fold));
		}
	}

	// wheels and struts
	for (int32 i = 0; i < TyreComponents.Num() && i < Geometry.Wheels.Num(); ++i)
	{
		const FRCWheelVisual& W = Geometry.Wheels[i];
		const crrc::Wheel& Wh = Fdm->wheels.wheels[static_cast<size_t>(W.Gear.WheelIndex)];
		const crrc::V3 P = Fdm->wheels.WheelPos(Wh, In);
		// the hardpoint is the tyre contact point: the wheel centre is one radius above
		const FVector C = FVector(P[0], P[1], P[2]) * crrc::FT_TO_M + FVector(0, 0, -W.Radius);
		TyreComponents[i]->SetRelativeLocation(RCBodyToUE(C));
		const FVector Top = W.Gear.bHinged ? W.Top : FVector(C.X, C.Y * 0.6, W.Top.Z);
		const FVector D = C - Top;
		UProceduralMeshComponent* St = StrutComponents[i];
		St->SetRelativeLocation(RCBodyToUE(Top));
		St->SetRelativeRotation(RCBodyToUE(D).Rotation());
		St->SetRelativeScale3D(FVector(FMath::Max(D.Size(), 0.001), W.Radius * 0.12, W.Radius * 0.12));
	}
}

// ------------------------------------------------------------------ HUD values

FVector ARCAircraftPawn::VelocityUE() const { return Fdm ? RCNedFtToUE(Fdm->vLocal) : FVector::ZeroVector; }


void ARCAircraftPawn::RCCrashTest(float SpeedKmh, const FString& Where)
{
	// a crash at a chosen speed onto a chosen part: checks every damage level without flying it
	if (!Fdm || FlightState != ERCFlightState::Flying) return;
	const FVector Fwd = GetActorForwardVector();
	TestVelocity = (Fwd * 0.5 - FVector::UpVector * 0.866).GetSafeNormal() * SpeedKmh / 3.6 * 100.0; // a 60 deg dive
	const double Half = AircraftSpec.Span * 0.5 * 0.9;
	if (Where == TEXT("wheel") && Geometry.Wheels.Num() > 0)
	{
		const int32 Id = Fdm->wheels.wheels[static_cast<size_t>(Geometry.Wheels[0].Gear.WheelIndex)].id;
		Crash(FString::Printf(TEXT("test: hardpoint %d overloaded"), Id));
		return;
	}
	const FVector Point = Where == TEXT("left")    ? FVector(0, -Half, 0)
	                      : Where == TEXT("right") ? FVector(0, Half, 0)
	                      : Where == TEXT("tail")  ? Geometry.TailPoint
	                                               : FVector(Geometry.PropPos.X, 0, 0);
	Crash(TEXT("test: hit the ground with the ") + Where, Point);
}

double ARCAircraftPawn::AirspeedMs() const { return Fdm ? Fdm->Vrel * crrc::FT_TO_M : 0.0; }

double ARCAircraftPawn::HeightAglM() const
{
	const FRCEnvironment* En = Env();
	if (!Fdm || !En) return 0.0;
	return -Fdm->pos[2] * crrc::FT_TO_M - En->GroundHeightM(Fdm->pos[0] * crrc::FT_TO_M, Fdm->pos[1] * crrc::FT_TO_M);
}

double ARCAircraftPawn::PropRpm() const { return Fdm ? FMath::Abs(Fdm->PropRpm()) : 0.0; }

double ARCAircraftPawn::MotorCurrentA() const { return Fdm ? Fdm->power.current : 0.0; }

double ARCAircraftPawn::BatteryLeft() const { return Fdm ? Fdm->power.batCapLeft : 0.0; }

bool ARCAircraftPawn::HasMotor() const { return Fdm && Fdm->power.HasEngine(); }
