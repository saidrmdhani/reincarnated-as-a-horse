#pragma once

#include "CoreMinimal.h"
#include "Foundation/PastureProbe.h"
#include "SuccessionProbe.generated.h"

// Two riders and one bite, server-authoritative. The first rider rides to a flower drift on the
// meadow and grazes (accepted: the server records it and removes the flower eaten), then bites the
// same spot again (refused: already grazed this season). The second asks to graze from the arena floor (refused:
// outside the living surface) and watches the first rider's bite arrive. Each client must grow the
// server's new ledger to the server's own life digest, and the eaten plant must be gone there.
//
//   EXTRA_ARGS="-FieldPatches=6x1 -SuccessionNoSave" ./Tools/test-server.sh GenerationField Succession SuccessionProbe
//   ./Tools/Succession/test-session.sh     # the same, then a late joiner that must grow the same digest
UCLASS()
class USuccessionProbe : public UPastureProbe
{
    GENERATED_BODY()
protected:
    virtual void Drive(AHorseRunner& Self, float DeltaTime) override;

private:
    int32 Role = -1;
    int32 Phase = 0;
    float PhaseStart = 0;
    uint64 InitialLedger = 0;
    int32 InitialDisturbances = 0; // A saved ledger may already hold bites from earlier runs.
    FVector2D Flower = FVector2D::ZeroVector; // The flower the first rider stops on.
    uint64 Eaten = 0; // What the first bite ate, before the refused repeat answers.
};

UCLASS()
class USuccessionProbeFeature : public UPastureProbeFeature
{
    GENERATED_BODY()
public:
    USuccessionProbeFeature() { ProbeClass = USuccessionProbe::StaticClass(); }
};
