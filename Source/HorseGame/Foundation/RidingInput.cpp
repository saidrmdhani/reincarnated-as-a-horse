#include "Foundation/RidingInput.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "UnrealClient.h"

bool FRidingInput::Active(const APlayerController* Player)
{
    if (!Player || !Player->IsLocalController() || Player->bShowMouseCursor || Player->IsMoveInputIgnored())
        return false;
    const auto* View = Player->GetWorld() ? Player->GetWorld()->GetGameViewport() : nullptr;
    return !View || !View->Viewport || View->Viewport->HasFocus() ||
        FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")) || !FApp::CanEverRender();
}
