#include "Features/InheritedBodies/InheritedBodyRepresentation.h"
#include "Features/InheritedBodies/InheritedBodies.h"
#include "Foundation/LowPolyMesh.h"
#include "Components/TextRenderComponent.h"
#include "ProceduralMeshComponent.h"

AInheritedBodyRepresentation::AInheritedBodyRepresentation()
{
    bReplicates = false;
    PrimaryActorTick.bCanEverTick = false;
    BodyMesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Body"));
    SetRootComponent(BodyMesh);
    BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Caption = CreateDefaultSubobject<UTextRenderComponent>(TEXT("ReconstructionLabel"));
    Caption->SetupAttachment(BodyMesh);
    Caption->SetText(FText::FromString(TEXT("SPECULATIVE RECONSTRUCTION")));
    Caption->SetHorizontalAlignment(EHTA_Center);
    Caption->SetWorldSize(16.f);
    Caption->SetRelativeLocation(FVector(0, 0, 110));
    LowPolyMesh::SetCaptionMaterial(*Caption);
    SetActorHiddenInGame(true);
}

void AInheritedBodyRepresentation::ClearObservation()
{
    ObservedId = 0;
    SetActorHiddenInGame(true);
}

bool AInheritedBodyRepresentation::ApplyObservation(uint64 IndividualId, bool bAlive, int32 Origin, int32 Genes,
                                                    const FVector& Ground, float Yaw)
{
    if (!IndividualId || !bAlive || Ground.ContainsNaN() || !FMath::IsFinite(Yaw))
    {
        ClearObservation();
        return false;
    }
    const auto Body = inheritedbodies::fromTraits(Origin, Genes);
    if (BuiltGenes != Body.genes)
    {
        const auto Mesh = inheritedbodies::reconstruct(Body);
        lowpoly::Shape Shape;
        Shape.reserve(Mesh.triangles.size() * 3);
        for (const auto& Triangle : Mesh.triangles)
        {
            const auto V = [&](unsigned Index) {
                const auto& P = Mesh.vertices[Index];
                return lowpoly::Vec{P.x * 100, P.y * 100, P.z * 100};
            };
            // The plain reconstruction uses conventional winding, while
            // lowpoly::face uses the opposite winding for Unreal.
            lowpoly::face(Shape, V(Triangle.a), V(Triangle.c), V(Triangle.b), lowpoly::paint(0x997c59));
        }
        BodyMesh->ClearAllMeshSections();
        LowPolyMesh::AddSection(*BodyMesh, 0, Shape, LowPolyMesh::Paint());
        BuiltGenes = Body.genes;
    }
    ObservedId = IndividualId;
    SetActorLocationAndRotation(Ground, FRotator(0, Yaw, 0));
    SetActorHiddenInGame(false);
    return true;
}
