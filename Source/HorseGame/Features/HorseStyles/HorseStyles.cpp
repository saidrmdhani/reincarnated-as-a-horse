#include "Features/HorseStyles/HorseStyles.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Features/HorseStyles/HorseLookComponent.h"
#include "Features/HorseStyles/HorseLookSave.h"
#include "Features/HorseStyles/RebirthOffice.h"
#include "Features/RideNaqeeb/RideNaqeeb.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "Pasture.h"
#include "TimerManager.h"

namespace
{
const TCHAR* const StyleNames[] = {
    TEXT("Crown"), TEXT("Sombrero"), TEXT("Bowler"), TEXT("Headphones"), TEXT("FlowerCrown"),
    TEXT("Shades"), TEXT("ShutterShades"), TEXT("PixelShades"),
    TEXT("Bandana"), TEXT("BellCollar"), TEXT("Saddlebags"), TEXT("Bedroll")
};
constexpr int32 StyleCount = UE_ARRAY_COUNT(StyleNames);
static_assert(StyleCount == UHorseStylesFeature::StyleCount);
// Bits within each slot form a cycle. Only the back permits both pieces at once.
constexpr uint16 WardrobeSlots[] = {0x01f, 0x0e0, 0x300, 0xc00};

uint16 CycleStyle(uint16 Current, uint8 Slot)
{
    if (Slot >= UE_ARRAY_COUNT(WardrobeSlots))
        return Current;
    const uint16 Mask = WardrobeSlots[Slot];
    const uint16 Worn = Current & Mask;
    const uint16 First = Mask & -Mask;
    const uint16 Next = Slot == 3 ? Worn + First : (Worn ? Worn << 1 : First);
    return (Current & ~Mask) | (Next & Mask);
}

USkeletalMesh* LoadStyle(int32 Index)
{
    const FString Path = FString::Printf(TEXT("/Game/Features/HorseStyles/SK_Style_%s.SK_Style_%s"), StyleNames[Index], StyleNames[Index]);
    return LoadObject<USkeletalMesh>(nullptr, *Path);
}
}

UHorseStylesFeature::UHorseStylesFeature()
{
    bEnabledByDefault = true;
}

const TCHAR* UHorseStylesFeature::StyleName(int32 Bit)
{
    return Bit >= 0 && Bit < StyleCount ? StyleNames[Bit] : nullptr;
}

void UHorseStylesFeature::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    if (GetWorld()->GetNetMode() != NM_DedicatedServer)
        for (int32 Index = 0; Index < StyleCount; ++Index)
            Models.Add(LoadStyle(Index));
}

void UHorseStylesFeature::HorseReady(AHorseRunner& Horse)
{
    AddReplicatedComponent<UHorseWardrobe>(Horse);
    AddReplicatedComponent<UHorseLookComponent>(Horse);
}

UHorseWardrobe::UHorseWardrobe()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bAllowTickOnDedicatedServer = false;
}

void UHorseWardrobe::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UHorseWardrobe, Outfit);
}

void UHorseWardrobe::ServerCycle_Implementation(uint8 Slot)
{
    if (Slot >= UE_ARRAY_COUNT(WardrobeSlots))
    {
        ClientInvalidSlot();
        return;
    }
    Outfit = CycleStyle(Outfit, Slot);
    GetOwner()->ForceNetUpdate();
}

void UHorseWardrobe::ClientInvalidSlot_Implementation()
{
    bRejected = true;
    UE_LOG(LogTemp, Display, TEXT("HorseStyles rejected unknown slot"));
}

void UHorseWardrobe::TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick)
{
    Super::TickComponent(Delta, Type, Tick);
    auto* Horse = CastChecked<AHorseRunner>(GetOwner());
    if (Horse->IsLocallyControlled())
        if (auto* PC = Cast<APlayerController>(Horse->GetController()); PC && !PC->bShowMouseCursor)
        {
            const FKey Keys[] = {EKeys::H, EKeys::J, EKeys::K, EKeys::L};
            for (uint8 Slot = 0; Slot < UE_ARRAY_COUNT(Keys); ++Slot)
                if (PC->WasInputKeyJustPressed(Keys[Slot]))
                    ServerCycle(Slot);
        }

    const uint16 Wanted = ShownOutfit();
    if (Displayed == Wanted)
        return;
    // A replicated outfit may arrive before RideNaqeeb has registered its mesh.
    auto* Leader = Horse->FindComponentByClass<UNaqeebMesh>();
    auto* Styles = GetWorld()->GetSubsystem<UHorseStylesFeature>();
    if (!Leader || !Styles || Styles->Models.Num() != StyleCount)
        return;
    Pieces.SetNum(StyleCount);
    for (int32 Index = 0; Index < StyleCount; ++Index)
    {
        auto& Piece = Pieces[Index];
        if (!(Wanted & (1 << Index)))
        {
            if (Piece)
                Piece->DestroyComponent();
            Piece = nullptr;
        }
        else if (!Piece && Styles->Models[Index])
        {
            Piece = NewObject<USkeletalMeshComponent>(Horse);
            Piece->SetupAttachment(Leader);
            Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Piece->SetSkeletalMesh(Styles->Models[Index]);
            Piece->SetLeaderPoseComponent(Leader);
            Piece->RegisterComponent();
        }
    }
    Displayed = Wanted;
    UE_LOG(LogTemp, Display, TEXT("HorseStyles %s outfit %x"), *Horse->GetName(), Wanted);
}

void UHorseWardrobe::Preview(uint16 Wanted)
{
    PreviewOutfit = Wanted;
    bPreviewing = true;
}

void UHorseWardrobe::EndPreview()
{
    bPreviewing = false;
}

bool UHorseWardrobe::Wearing(uint16 Expected) const
{
    if (Displayed != Expected || Outfit != Expected || Pieces.Num() != StyleCount)
        return false;
    auto* Leader = GetOwner()->FindComponentByClass<UNaqeebMesh>();
    for (int32 Index = 0; Index < StyleCount; ++Index)
    {
        auto* Piece = Pieces[Index].Get();
        if (!!Piece != !!(Expected & (1 << Index)))
            return false;
        if (Piece && (!Piece->IsRegistered() || Piece->LeaderPoseComponent.Get() != Leader ||
                      !Piece->GetSkeletalMeshAsset() || Piece->GetAttachParent() != Leader))
            return false;
    }
    return true;
}

namespace HorseStylesSetup
{
const TCHAR* SaveSlot = TEXT("HorseLook");
const TCHAR* Folder = TEXT("/Game/Features/HorseStyles");
// The office camera circles the horse's front-left shoulder and drifts a little on its own.
constexpr float Distance = 540, Rise = 85, Shoulder = -52, Drift = 14, Offset = 13;
} // namespace HorseStylesSetup

bool UHorseLookSave::Exists()
{
    return UGameplayStatics::DoesSaveGameExist(HorseStylesSetup::SaveSlot, 0);
}

TOptional<FHorseLook> UHorseLookSave::Load()
{
    if (!Exists())
        return {};
    const auto* Save = Cast<UHorseLookSave>(UGameplayStatics::LoadGameFromSlot(HorseStylesSetup::SaveSlot, 0));
    FString Why;
    if (!Save || !HorseLook::Check(Save->Look, Why))
        return {};
    return Save->Look;
}

bool UHorseLookSave::Store(const FHorseLook& Stamped)
{
    auto* Save = Cast<UHorseLookSave>(UGameplayStatics::CreateSaveGameObject(UHorseLookSave::StaticClass()));
    Save->Look = Stamped;
    return UGameplayStatics::SaveGameToSlot(Save, HorseStylesSetup::SaveSlot, 0);
}

UHorseLookComponent* UHorseStylesFeature::LookOf(const AActor* Horse)
{
    return Horse ? Horse->FindComponentByClass<UHorseLookComponent>() : nullptr;
}

bool UHorseStylesFeature::HasSavedLook()
{
    return UHorseLookSave::Load().IsSet();
}

UMaterialInterface* UHorseStylesFeature::CoatMaterial()
{
    if (!bLoadedCoat)
    {
        bLoadedCoat = true;
        const FString Path = FString::Printf(TEXT("%s/Coat.Coat"), HorseStylesSetup::Folder);
        Coat = LoadObject<UMaterialInterface>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
    }
    return Coat;
}

bool UHorseStylesFeature::OpenOffice(APlayerController& Player, TFunction<void(bool bStamped)> Done)
{
    APawn* Pawn = Player.GetPawn();
    UHorseLookComponent* Look = LookOf(Pawn);
    UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
    if (Office.IsValid() || !Look || !Viewport)
        return false;
    Visitor = &Player;
    OnClosed = MoveTemp(Done);
    // Mid-blend, the view target is still the outgoing one. Return to where the blend was heading.
    AActor* Pending = Player.PlayerCameraManager ? Player.PlayerCameraManager->PendingViewTarget.Target.Get() : nullptr;
    PreviousView = Pending ? Pending : Player.GetViewTarget();
    Orbit = 0;
    OfficeTime = 0;
    OfficeCamera = GetWorld()->SpawnActor<ACameraActor>(Pawn->GetActorLocation(), FRotator::ZeroRotator);
    OfficeCamera->GetCameraComponent()->SetFieldOfView(55);
    OfficeCamera->GetCameraComponent()->bConstrainAspectRatio = false;
    Frame(0, 0);
    Player.SetViewTargetWithBlend(OfficeCamera.Get(), .45f, VTBlend_EaseInOut, 2);
    Look->ShowOwnTag(true);
    Office = SNew(SRebirthOffice, this, Look, !HasSavedLook());
    Viewport->AddViewportWidgetContent(Office.ToSharedRef(), 200);
    Player.FlushPressedKeys();
    Player.SetShowMouseCursor(true);
    Player.SetInputMode(
        FInputModeUIOnly().SetWidgetToFocus(Office).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
    UE_LOG(LogTemp, Display, TEXT("HorseStyles opened the Rebirth Office"));
    return true;
}

void UHorseStylesFeature::Frame(float DeltaTime, float Turn)
{
    using namespace HorseStylesSetup;
    const APawn* Pawn = Visitor.IsValid() ? Visitor->GetPawn() : nullptr;
    if (!Pawn || !OfficeCamera)
        return;
    OfficeTime += DeltaTime;
    Orbit += Turn;
    const FVector Center = Pawn->GetActorLocation() + FVector(0, 0, 25);
    const float Yaw = Pawn->GetActorRotation().Yaw + Shoulder + Orbit + Drift * FMath::Sin(OfficeTime * .45f);
    FVector Eye = Center + FRotator(0, Yaw, 0).Vector() * Distance + FVector(0, 0, Rise);
    // Come in front of trees and fences instead of looking through them.
    FHitResult Hit;
    FCollisionQueryParams Params(TEXT("RebirthOffice"), false, Pawn);
    if (GetWorld()->LineTraceSingleByChannel(Hit, Center, Eye, ECC_Camera, Params))
        Eye = Hit.Location + Hit.ImpactNormal * 15;
    FRotator View = (Center - Eye).Rotation();
    // Turn slightly left so the horse stands to the right of the form.
    View.Yaw -= Offset;
    OfficeCamera->SetActorLocationAndRotation(Eye, View);
}

void UHorseStylesFeature::CloseOffice(bool bStamp, const FHorseLook& Draft)
{
    APlayerController* Player = Visitor.Get();
    APawn* Pawn = Player ? Player->GetPawn() : nullptr;
    if (UHorseLookComponent* Look = LookOf(Pawn))
    {
        Look->ShowOwnTag(false);
        if (bStamp)
        {
            Look->Request(Draft);
            if (!UHorseLookSave::Store(Draft))
                UE_LOG(LogTemp, Warning, TEXT("HorseStyles could not save the stamped look for the next ride"));
            UE_LOG(LogTemp, Display, TEXT("HorseStyles stamped a new look for %s"), *Draft.Name);
        }
        else
            Look->EndPreview();
    }
    if (bStamp)
        if (auto* Character = Cast<ACharacter>(Pawn))
        {
            // A happy hop, which every rider sees.
            Character->Jump();
            FTimerHandle Release;
            GetWorld()->GetTimerManager().SetTimer(
                Release, FTimerDelegate::CreateWeakLambda(Character, [Character]() { Character->StopJumping(); }), .2f,
                false);
        }
    if (Office.IsValid())
        if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
            Viewport->RemoveViewportWidgetContent(Office.ToSharedRef());
    Office.Reset();
    if (Player)
    {
        if (PreviousView.IsValid() && PreviousView.Get() != OfficeCamera.Get())
            Player->SetViewTargetWithBlend(PreviousView.Get(), .45f, VTBlend_EaseInOut, 2);
        else if (Pawn)
            Player->SetViewTargetWithBlend(Pawn, .45f, VTBlend_EaseInOut, 2);
        Player->SetShowMouseCursor(false);
        Player->SetInputMode(FInputModeGameOnly());
    }
    // Leave the camera until the blend away from it ends.
    if (OfficeCamera)
        OfficeCamera->SetLifeSpan(1.f);
    OfficeCamera = nullptr;
    TFunction<void(bool)> Done = MoveTemp(OnClosed);
    OnClosed = nullptr;
    if (Done)
        Done(bStamp);
}

void UHorseStylesFeature::Deinitialize()
{
    if (Office.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Office.ToSharedRef());
    Office.Reset();
    OnClosed = nullptr;
    Super::Deinitialize();
}

void UHorseStylesProbe::Drive(AHorseRunner& Self, float Delta)
{
    auto* Wardrobe = Self.FindComponentByClass<UHorseWardrobe>();
    if (Wardrobe && !bSent && Elapsed > .3f)
    {
        bSent = true;
        for (int32 Slot : {0, 1, 2, 3, 3, 3, 255})
            Wardrobe->ServerCycle(Slot);
    }
}

void UHorseStylesProbe::Watch(AHorseRunner& Peer, float Delta)
{
    auto* Wardrobe = Peer.FindComponentByClass<UHorseWardrobe>();
    auto* PC = GetWorld()->GetFirstPlayerController();
    APawn* Local = PC ? PC->GetPawn().Get() : nullptr;
    auto* Own = Local ? Local->FindComponentByClass<UHorseWardrobe>() : nullptr;
    if (Wardrobe && Own && Own->bRejected && Own->Wearing(0xd21) && Wardrobe->Wearing(0xd21))
        Pass(TEXT("five fitted pieces on both riders and invalid slot rejected"));
    else if (Elapsed > 10)
        Fail(TEXT("outfit replication or pose attachment failed"));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHorseStylesTest, "HorseGame.HorseStyles.Wardrobe",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHorseStylesTest::RunTest(const FString&)
{
    auto* Naqeeb = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Features/RideNaqeeb/Naqeeb.Naqeeb"));
    if (!TestNotNull(TEXT("Naqeeb"), Naqeeb))
        return false;
    for (int32 Index = 0; Index < StyleCount; ++Index)
    {
        auto* Model = LoadStyle(Index);
        if (TestNotNull(StyleNames[Index], Model))
            TestTrue(TEXT("Shares Naqeeb skeleton"), Model->GetSkeleton() == Naqeeb->GetSkeleton());
    }
    for (uint8 Slot = 0; Slot < UE_ARRAY_COUNT(WardrobeSlots); ++Slot)
    {
        uint16 Other = 0xd21 & ~WardrobeSlots[Slot], Outfit = Other, Seen = 0;
        for (int32 Step = 0; Step < 6; ++Step)
        {
            Outfit = CycleStyle(Outfit, Slot);
            TestTrue(TEXT("Independent slots"), (Outfit & ~WardrobeSlots[Slot]) == Other);
            Seen |= Outfit & WardrobeSlots[Slot];
            if (Outfit == Other)
                break;
        }
        TestEqual(TEXT("All choices reachable"), Seen, WardrobeSlots[Slot]);
        TestEqual(TEXT("Can remove"), Outfit, Other);
    }
    TestTrue(TEXT("Unknown slot ignored"), CycleStyle(0xd21, 255) == 0xd21);
    return true;
}
#endif
