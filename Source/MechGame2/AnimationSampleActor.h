#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Animation/AnimSequence.h"
#include "AnimationSampleActor.generated.h"

class UPoseableMeshComponent;

USTRUCT(BlueprintType)
struct FSampledFrameBoneTransforms
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Animation")
    TArray<FTransform> BoneTransforms;
};

USTRUCT()
struct FBoneHierarchyInfo
{
    GENERATED_BODY()

    UPROPERTY()
    int32 BoneIndex;

    UPROPERTY()
    int32 ParentIndex;

    UPROPERTY()
    int32 HierarchyDepth;

    UPROPERTY()
    FName BoneName;

    FBoneHierarchyInfo()
        : BoneIndex(INDEX_NONE)
        , ParentIndex(INDEX_NONE)
        , HierarchyDepth(0)
        , BoneName(NAME_None)
    {}
};

UCLASS()
class MECHGAME2_API AAnimationSamplerActor : public AActor
{
    GENERATED_BODY()

public:
    AAnimationSamplerActor();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Animation")
    UAnimSequence* AnimSequence;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Animation")
    USkeletalMesh* SkeletalMesh;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Animation")
    TArray<FSampledFrameBoneTransforms> SampledFrames;
    
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Animation")
    UPoseableMeshComponent* PoseableMeshComponent;

    UFUNCTION(CallInEditor, BlueprintCallable, Category = "Animation")
    void SampleAnimation();
    
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bShowBoneGizmos = false;
    
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    float GizmoSize = 5.0f;
    
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    TArray<FName> BonesToVisualize;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bShowBoneGizmosInEditor = true;

    UPROPERTY()
    int32 LastAppliedFrame = -1;
    
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    bool bPersistPoseInEditor = true;
    
#if WITH_EDITOR
    virtual bool ShouldTickIfViewportsOnly() const override { return bShowBoneGizmosInEditor; }
    virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Playback")
    bool bUseInterpolation = true;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Tick(float DeltaTime) override;

private:
    void ApplySampledFrameToMesh(int32 FrameIndex, float Alpha);
    void BuildBoneHierarchy();
    void ApplyTransformsHierarchically(const TArray<FTransform>& FrameTransforms);
    bool SaveSampledDataToJson(const TArray<FSampledFrameBoneTransforms>& SampledData, float InFrameTime) const;
    bool LoadSampledDataFromJson();

    int32 CurrentFrame = 0;
    bool bCanPlaySample = false;
    float AccumulatedTime = 0.0f;
    float FrameTime = 0.0f;
    TArray<FTransform> LoadedBoneTransforms;
    int32 NumFrames = 0;

    // Bone hierarchy data
    TArray<FBoneHierarchyInfo> BoneHierarchy;
    TMap<int32, TArray<int32>> DepthToBoneIndices; // Maps depth level to bone indices at that depth

    // Constants
    static constexpr float GIZMO_THICKNESS = 0.5f;
};
