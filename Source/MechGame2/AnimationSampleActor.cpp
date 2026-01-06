#include "AnimationSampleActor.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimData/AnimDataModel.h"
#include "AnimationRuntime.h"
#include "Animation/AnimSequenceHelpers.h"
#include "Components/PoseableMeshComponent.h"
#include "DrawDebugHelpers.h"

AAnimationSamplerActor::AAnimationSamplerActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    PoseableMeshComponent = CreateDefaultSubobject<UPoseableMeshComponent>(TEXT("PoseableMeshComponent"));
    RootComponent = PoseableMeshComponent;
}

#if WITH_EDITOR
void AAnimationSamplerActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);

    if (bPersistPoseInEditor && LastAppliedFrame >= 0 && GetWorld() && !GetWorld()->IsPlayInEditor())
    {
        ApplySampledFrameToMesh(LastAppliedFrame, 0.0f);
    }
}
#endif

void AAnimationSamplerActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Super::EndPlay(EndPlayReason);

    if (bPersistPoseInEditor && LastAppliedFrame >= 0)
    {
        ApplySampledFrameToMesh(LastAppliedFrame, 0.0f);
    }
}

void AAnimationSamplerActor::BuildBoneHierarchy()
{
    if (!SkeletalMesh)
        return;

    const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
    const int32 NumBones = RefSkeleton.GetNum();

    BoneHierarchy.Empty(NumBones);
    DepthToBoneIndices.Empty();

    // First pass: build hierarchy info and calculate depths
    for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
    {
        FBoneHierarchyInfo HierarchyInfo;
        HierarchyInfo.BoneIndex = BoneIndex;
        HierarchyInfo.BoneName = RefSkeleton.GetBoneName(BoneIndex);
        HierarchyInfo.ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);

        // Calculate hierarchy depth by traversing up to root
        int32 Depth = 0;
        int32 CurrentParent = HierarchyInfo.ParentIndex;
        while (CurrentParent != INDEX_NONE)
        {
            Depth++;
            CurrentParent = RefSkeleton.GetParentIndex(CurrentParent);
        }
        HierarchyInfo.HierarchyDepth = Depth;

        BoneHierarchy.Add(HierarchyInfo);

        // Add to depth map
        if (!DepthToBoneIndices.Contains(Depth))
        {
            DepthToBoneIndices.Add(Depth, TArray<int32>());
        }
        DepthToBoneIndices[Depth].Add(BoneIndex);
    }

    UE_LOG(LogTemp, Log, TEXT("Built bone hierarchy: %d bones across %d depth levels"), 
           NumBones, DepthToBoneIndices.Num());
}

void AAnimationSamplerActor::ApplyTransformsHierarchically(const TArray<FTransform>& FrameTransforms)
{
    if (!PoseableMeshComponent || !SkeletalMesh || FrameTransforms.Num() == 0)
        return;

    const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
    TArray<FTransform> WorldTransforms;
    WorldTransforms.SetNum(FrameTransforms.Num());

    // Sort depth keys to process in order (root to leaves)
    TArray<int32> DepthKeys;
    DepthToBoneIndices.GetKeys(DepthKeys);
    DepthKeys.Sort();

    // Process bones level by level (parents before children)
    for (int32 Depth : DepthKeys)
    {
        const TArray<int32>& BonesAtDepth = DepthToBoneIndices[Depth];

        for (int32 BoneIndex : BonesAtDepth)
        {
            if (!FrameTransforms.IsValidIndex(BoneIndex))
                continue;

            const FBoneHierarchyInfo& HierarchyInfo = BoneHierarchy[BoneIndex];
            const FTransform& LocalTransform = FrameTransforms[BoneIndex];

            if (HierarchyInfo.ParentIndex == INDEX_NONE)
            {
                // Root bone - local transform IS world transform
                WorldTransforms[BoneIndex] = LocalTransform;
                PoseableMeshComponent->SetBoneTransformByName(
                    HierarchyInfo.BoneName, 
                    LocalTransform, 
                    EBoneSpaces::ComponentSpace
                );
            }
            else
            {
                // Child bone - calculate world transform from parent
                if (WorldTransforms.IsValidIndex(HierarchyInfo.ParentIndex))
                {
                    const FTransform& ParentWorldTransform = WorldTransforms[HierarchyInfo.ParentIndex];
                    WorldTransforms[BoneIndex] = LocalTransform * ParentWorldTransform;
                    
                    PoseableMeshComponent->SetBoneTransformByName(
                        HierarchyInfo.BoneName, 
                        WorldTransforms[BoneIndex], 
                        EBoneSpaces::ComponentSpace
                    );
                }
            }
        }
    }
}

bool AAnimationSamplerActor::SaveSampledDataToJson(const TArray<FSampledFrameBoneTransforms>& SampledData, float InFrameTime) const
{
    if (!AnimSequence || SampledData.Num() == 0 || !SkeletalMesh)
        return false;

    const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
    FString JsonString;
    TSharedPtr<FJsonObject> RootObject = MakeShared<FJsonObject>();

    RootObject->SetStringField("AnimationName", AnimSequence->GetName());
    RootObject->SetNumberField("FrameTime", InFrameTime);
    RootObject->SetNumberField("NumFrames", SampledData.Num());
    RootObject->SetNumberField("NumBones", RefSkeleton.GetNum());

    // Store bone hierarchy information
    TArray<TSharedPtr<FJsonValue>> BoneInfoArray;
    for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
    {
        TSharedPtr<FJsonObject> BoneInfo = MakeShared<FJsonObject>();
        BoneInfo->SetStringField("BoneName", RefSkeleton.GetBoneName(BoneIndex).ToString());
        BoneInfo->SetNumberField("ParentIndex", RefSkeleton.GetParentIndex(BoneIndex));
        BoneInfoArray.Add(MakeShared<FJsonValueObject>(BoneInfo));
    }
    RootObject->SetArrayField("BoneHierarchy", BoneInfoArray);

    // Create frames array
    TArray<TSharedPtr<FJsonValue>> FramesArray;

    for (int32 FrameIndex = 0; FrameIndex < SampledData.Num(); ++FrameIndex)
    {
        TSharedPtr<FJsonObject> FrameObject = MakeShared<FJsonObject>();
        FrameObject->SetNumberField("FrameIndex", FrameIndex);

        TArray<TSharedPtr<FJsonValue>> BonesArray;

        for (int32 BoneIndex = 0; BoneIndex < SampledData[FrameIndex].BoneTransforms.Num(); ++BoneIndex)
        {
            TSharedPtr<FJsonObject> TransformObject = MakeShared<FJsonObject>();
            const FTransform& Transform = SampledData[FrameIndex].BoneTransforms[BoneIndex];

            const FVector Location = Transform.GetLocation();
            TransformObject->SetNumberField("LocX", Location.X);
            TransformObject->SetNumberField("LocY", Location.Y);
            TransformObject->SetNumberField("LocZ", Location.Z);

            const FQuat Rotation = Transform.GetRotation();
            TransformObject->SetNumberField("RotX", Rotation.X);
            TransformObject->SetNumberField("RotY", Rotation.Y);
            TransformObject->SetNumberField("RotZ", Rotation.Z);
            TransformObject->SetNumberField("RotW", Rotation.W);

            const FVector Scale = Transform.GetScale3D();
            TransformObject->SetNumberField("ScaleX", Scale.X);
            TransformObject->SetNumberField("ScaleY", Scale.Y);
            TransformObject->SetNumberField("ScaleZ", Scale.Z);

            BonesArray.Add(MakeShared<FJsonValueObject>(TransformObject));
        }

        FrameObject->SetArrayField("Bones", BonesArray);
        FramesArray.Add(MakeShared<FJsonValueObject>(FrameObject));
    }

    RootObject->SetArrayField("Frames", FramesArray);

    if (FJsonSerializer::Serialize(RootObject.ToSharedRef(), TJsonWriterFactory<>::Create(&JsonString)))
    {
        const FString FilePath = FPaths::ProjectSavedDir() / TEXT("AnimationSamples") / (AnimSequence->GetName() + TEXT(".json"));
        return FFileHelper::SaveStringToFile(JsonString, *FilePath);
    }
    return false;
}

bool AAnimationSamplerActor::LoadSampledDataFromJson()
{
    if (!AnimSequence || !SkeletalMesh)
    {
        UE_LOG(LogTemp, Error, TEXT("AnimSequence or SkeletalMesh is null"));
        return false;
    }

    const FString FilePath = FPaths::ProjectSavedDir() / TEXT("AnimationSamples") / (AnimSequence->GetName() + TEXT(".json"));
    FString JsonString;

    if (!FFileHelper::LoadFileToString(JsonString, *FilePath))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to load JSON file: %s"), *FilePath);
        return false;
    }

    TSharedPtr<FJsonObject> RootObject;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);

    if (!FJsonSerializer::Deserialize(Reader, RootObject))
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to deserialize JSON"));
        return false;
    }

    FrameTime = RootObject->GetNumberField("FrameTime");
    if (FrameTime <= 0.0f)
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid FrameTime: %f"), FrameTime);
        return false;
    }

    NumFrames = RootObject->GetNumberField("NumFrames");
    const int32 NumBones = RootObject->GetNumberField("NumBones");

    if (NumFrames <= 0 || NumBones <= 0)
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid NumFrames (%d) or NumBones (%d)"), NumFrames, NumBones);
        return false;
    }

    LoadedBoneTransforms.Empty();
    LoadedBoneTransforms.Reserve(NumFrames * NumBones);

    const TArray<TSharedPtr<FJsonValue>>& FramesArray = RootObject->GetArrayField("Frames");
    if (FramesArray.Num() != NumFrames)
    {
        UE_LOG(LogTemp, Error, TEXT("Frame count mismatch: Expected %d, got %d"), NumFrames, FramesArray.Num());
        return false;
    }

    for (int32 FrameIndex = 0; FrameIndex < FramesArray.Num(); ++FrameIndex)
    {
        const TSharedPtr<FJsonObject>& FrameObject = FramesArray[FrameIndex]->AsObject();
        const TArray<TSharedPtr<FJsonValue>>& BonesArray = FrameObject->GetArrayField("Bones");

        if (BonesArray.Num() != NumBones)
        {
            UE_LOG(LogTemp, Error, TEXT("Frame %d bone count mismatch: Expected %d, got %d"),
                   FrameIndex, NumBones, BonesArray.Num());
            return false;
        }

        for (const TSharedPtr<FJsonValue>& BoneValue : BonesArray)
        {
            const TSharedPtr<FJsonObject>& TransformObject = BoneValue->AsObject();

            const FVector Location(
                TransformObject->GetNumberField("LocX"),
                TransformObject->GetNumberField("LocY"),
                TransformObject->GetNumberField("LocZ")
            );

            const FQuat Rotation(
                TransformObject->GetNumberField("RotX"),
                TransformObject->GetNumberField("RotY"),
                TransformObject->GetNumberField("RotZ"),
                TransformObject->GetNumberField("RotW")
            );

            const FVector Scale(
                TransformObject->GetNumberField("ScaleX"),
                TransformObject->GetNumberField("ScaleY"),
                TransformObject->GetNumberField("ScaleZ")
            );

            LoadedBoneTransforms.Add(FTransform(Rotation, Location, Scale));
        }
    }

    if (LoadedBoneTransforms.Num() != NumFrames * NumBones)
    {
        UE_LOG(LogTemp, Error, TEXT("Transform count mismatch: Expected %d, got %d"),
               NumFrames * NumBones, LoadedBoneTransforms.Num());
        return false;
    }

    UE_LOG(LogTemp, Log, TEXT("Successfully loaded %d transforms for %d frames (%d bones per frame)"),
           LoadedBoneTransforms.Num(), NumFrames, NumBones);
    return true;
}

void AAnimationSamplerActor::SampleAnimation()
{
    if (!AnimSequence || !SkeletalMesh || AnimSequence->GetSkeleton() != SkeletalMesh->GetSkeleton())
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid animation or mesh setup"));
        return;
    }

    const float SequenceLength = AnimSequence->GetPlayLength();
    const float FrameRate = AnimSequence->GetSamplingFrameRate().AsDecimal();

    if (FrameRate <= 0.0f)
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid frame rate: %f"), FrameRate);
        return;
    }

    FrameTime = 1.0f / FrameRate;
    const int32 NumTotalFrames = FMath::CeilToInt(SequenceLength * FrameRate);

    SampledFrames.Empty(NumTotalFrames);

    const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
    const int32 NumBones = RefSkeleton.GetNum();

    // Sample each frame
    for (int32 Frame = 0; Frame < NumTotalFrames; ++Frame)
    {
        const float TimePos = Frame * FrameTime;
        FSampledFrameBoneTransforms FrameData;
        FrameData.BoneTransforms.SetNum(NumBones);

        for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
        {
            FTransform BoneTransform;
            const FSkeletonPoseBoneIndex PoseBoneIndex(BoneIndex);
            AnimSequence->GetBoneTransform(BoneTransform, PoseBoneIndex, TimePos, false);
            FrameData.BoneTransforms[BoneIndex] = BoneTransform;
        }

        SampledFrames.Add(FrameData);
    }

    const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("AnimationSamples"));
    IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

    if (!PlatformFile.DirectoryExists(*Directory))
    {
        PlatformFile.CreateDirectoryTree(*Directory);
    }

    if (SaveSampledDataToJson(SampledFrames, FrameTime))
    {
        UE_LOG(LogTemp, Log, TEXT("Successfully saved %d frames to JSON"), NumTotalFrames);
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to save sampled animation data to JSON"));
    }

    SampledFrames.Empty();
    SampledFrames.Shrink();
}

void AAnimationSamplerActor::BeginPlay()
{
    Super::BeginPlay();

    if (!AnimSequence || !SkeletalMesh || AnimSequence->GetSkeleton() != SkeletalMesh->GetSkeleton())
    {
        UE_LOG(LogTemp, Error, TEXT("Invalid setup for animation playback"));
        return;
    }

    if (!LoadSampledDataFromJson())
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to load animation data from JSON"));
        return;
    }

    BuildBoneHierarchy();

    PoseableMeshComponent->SetSkeletalMesh(SkeletalMesh);
    CurrentFrame = 0;
    AccumulatedTime = 0.0f;
    bCanPlaySample = true;

    UE_LOG(LogTemp, Log, TEXT("Animation playback initialized: %d frames, %f frame time"),
           NumFrames, FrameTime);
}

void AAnimationSamplerActor::ApplySampledFrameToMesh(int32 FrameIndex, float Alpha)
{
    if (!PoseableMeshComponent || !SkeletalMesh)
        return;

    if (FrameIndex < 0 || FrameIndex >= NumFrames)
    {
        UE_LOG(LogTemp, Warning, TEXT("Invalid frame index: %d (valid range: 0-%d)"), FrameIndex, NumFrames - 1);
        return;
    }

    LastAppliedFrame = FrameIndex;

    const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
    const int32 BonesPerFrame = RefSkeleton.GetNum();
    const int32 CurrentFrameStartIndex = FrameIndex * BonesPerFrame;

    TArray<FTransform> FrameTransforms;
    FrameTransforms.SetNum(BonesPerFrame);

    if (!bUseInterpolation || Alpha >= 1.0f)
    {
        // No interpolation - copy frame directly
        for (int32 BoneIndex = 0; BoneIndex < BonesPerFrame; ++BoneIndex)
        {
            const int32 TransformIndex = CurrentFrameStartIndex + BoneIndex;
            if (LoadedBoneTransforms.IsValidIndex(TransformIndex))
            {
                FrameTransforms[BoneIndex] = LoadedBoneTransforms[TransformIndex];
            }
        }
    }
    else
    {
        // Interpolate between current and next frame
        const int32 NextFrame = (FrameIndex + 1) % NumFrames;
        const int32 NextFrameStartIndex = NextFrame * BonesPerFrame;

        for (int32 BoneIndex = 0; BoneIndex < BonesPerFrame; ++BoneIndex)
        {
            const int32 CurrentTransformIndex = CurrentFrameStartIndex + BoneIndex;
            const int32 NextTransformIndex = NextFrameStartIndex + BoneIndex;

            if (LoadedBoneTransforms.IsValidIndex(CurrentTransformIndex) &&
                LoadedBoneTransforms.IsValidIndex(NextTransformIndex))
            {
                const FTransform& CurrentTransform = LoadedBoneTransforms[CurrentTransformIndex];
                const FTransform& NextTransform = LoadedBoneTransforms[NextTransformIndex];

                FTransform InterpolatedTransform;
                InterpolatedTransform.Blend(CurrentTransform, NextTransform, Alpha);
                FrameTransforms[BoneIndex] = InterpolatedTransform;
            }
        }
    }

    // Apply all transforms hierarchically
    ApplyTransformsHierarchically(FrameTransforms);
}

void AAnimationSamplerActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    // Draw debug gizmos
    if ((bShowBoneGizmos || bShowBoneGizmosInEditor) && PoseableMeshComponent && SkeletalMesh)
    {
        const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();

        for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
        {
            const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);

            if (BonesToVisualize.Num() > 0 && !BonesToVisualize.Contains(BoneName))
                continue;

            const FTransform BoneTransform = PoseableMeshComponent->GetBoneTransformByName(BoneName, EBoneSpaces::WorldSpace);

            DrawDebugCoordinateSystem(GetWorld(), BoneTransform.GetLocation(),
                BoneTransform.Rotator(), GizmoSize, false, -1.0f, 0, GIZMO_THICKNESS);

            DrawDebugString(GetWorld(), BoneTransform.GetLocation(),
                BoneName.ToString(), nullptr, FColor::White, 0.0f, true);
        }
    }

    if (!bCanPlaySample || NumFrames == 0)
        return;

    AccumulatedTime += DeltaTime;

    if (bUseInterpolation)
    {
        while (AccumulatedTime >= FrameTime)
        {
            CurrentFrame = (CurrentFrame + 1) % NumFrames;
            AccumulatedTime -= FrameTime;
        }

        const float Alpha = AccumulatedTime / FrameTime;
        ApplySampledFrameToMesh(CurrentFrame, Alpha);
    }
    else
    {
        if (AccumulatedTime >= FrameTime)
        {
            ApplySampledFrameToMesh(CurrentFrame, 1.0f);
            CurrentFrame = (CurrentFrame + 1) % NumFrames;
            AccumulatedTime -= FrameTime;
        }
    }
}
