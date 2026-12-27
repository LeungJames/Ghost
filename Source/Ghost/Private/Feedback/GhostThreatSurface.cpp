#include "GhostWeaponVisuals.h"

namespace GhostWeaponVisuals
{
// Always draw the silhouette and danger boundary. Cosmetic density, weapon trails,
// ground residue and HUD settings must not remove the player's timing information.
void FView::Threat(const FThreatSignal& Signal) const
{
	const bool bBlue = Signal.Type == EGhostThreatType::Blue;
	const float T = FMath::Clamp(Signal.Progress,0.f,1.f);
	const float Pulse = 1.f - FMath::SmoothStep(0.f,.078f,FMath::Abs(T-.94f));
	const float A = .64f + T*.21f + Pulse*.15f;
	const FLinearColor HueColor = bBlue ? FLinearColor(.012f,.26f,1.f) : FLinearColor(1.f,.007f,.023f);
	const FLinearColor Rim = FMath::Lerp(HueColor,FLinearColor::White,.39f + Pulse*.56f);
	const FVector P = Signal.Crest + ToEye*77.;
	const FVector Z = FVector::UpVector;
	auto Trace = [&](FVector Start, FVector End, FVector Normal, float Width, FLinearColor Tint, float Opacity)
	{
		const FVector Cross = (End-Start).Cross(Normal).GetSafeNormal() * Width;
		Light.Point(Start-Cross,Tint,0);
		Light.Point(Start,Tint,Opacity);
		Light.Point(Start+Cross,Tint,0);
		Light.Point(End-Cross,Tint,0);
		Light.Point(End,Tint,Opacity);
		Light.Point(End+Cross,Tint,0);
		Light.Bridge(3);
	};
	Light.Halo(P,Right*75,Up*75,HueColor,A*.45f);
	Light.Star(P,Right*(26.+Pulse*64.),Up*(4.+Pulse*4.),Rim,Pulse);
	if (bBlue)
	{
		// Paired facets close toward the seam. The bright edge always points inward.
		const double Gap = 5. + 34.*FMath::Square(1.-T);
		for (double Sign : {-1.,1.})
		{
			const FVector Side = Right*Sign;
			const FVector Tip = P+Side*Gap;
			const FVector Spine = Tip+Side*11.;
			const FVector Tail = Tip+Side*21.;
			for (double Y : {-1.,1.})
			{
				const FVector Hilt = Tip + Up*(31.*Y) + Side*22.;
				const int32 Base = Light.V.Num();
				Light.Point(Tip,Rim,A);
				Light.Point(Spine,HueColor,A*.8f);
				Light.Point(Tail,HueColor,0.f);
				Light.Point(Hilt,HueColor,A);
				Light.Indices.Append({Base,Base+1,Base+3,Base+1,Base+2,Base+3});
				Trace(Hilt,Tip,ToEye,2.7f,Rim,A);
				Trace(Hilt+Side*8.,Spine+Side*8.,ToEye,2.f,HueColor,A*.67f);
			}
			Light.Star(Tip,Side*11,Up*6,Rim,A);
		}
		Light.Ring(P,Right,Up,18.f+45.f*(1.f-T),4.f,HueColor,HueColor,A*.43f);
		Light.Star(P,Up*(13.+Pulse*26.),Right*3,Rim,A);
		return;
	}

	const float Radius = Signal.Radius;
	const FVector Center = Signal.Floor;
	const FVector X = FVector::ForwardVector, Y = FVector::RightVector;
	Light.Ring(Center,X,Y,Radius,12.f,HueColor,Rim,A);
	Light.Ring(Center,X,Y,Radius*(.13f+.86f*T),8.f,HueColor,HueColor,A*.67f);
	for (int32 I = 0; I < 3; ++I)
	{
		auto Corner = [&](int32 Index)
		{
			return Up*FMath::Cos(Index*UE_TWO_PI/3.f) + Right*FMath::Sin(Index*UE_TWO_PI/3.f);
		};
		const FVector D = Corner(I);
		const FVector Tip = P+D*(22.+18.*T);
		const FVector Next = P+Corner(I+1)*(22.+18.*T);
		Trace(Tip,Next,ToEye,6.f,HueColor,A);
		Trace(Tip,Next,ToEye,1.7f,Rim,A);
		const FVector Kink = P+D*13.+D.Cross(ToEye)*(5.+I);
		Trace(P,Kink,ToEye,3.f,HueColor,A);
		Trace(Kink,Tip,ToEye,2.f,Rim,A*.64f);
		Light.Star(Tip,D*(10.+Pulse*25.),D.Cross(ToEye)*5.,Rim,A);
	}
	// Fixed radial fractures reveal outwards without flickering between frames.
	for (int32 I=0; I<9; ++I)
	{
		const FVector D = X.RotateAngleAxis(40.f*I+13.f,Z);
		const FVector Side = D.Cross(Z);
		const float Reach = Radius * FMath::Clamp(.15f+T-.05f*(I%4),.15f,1.f);
		const FVector Joint = Center + D*(Reach*.44) + Side*(Reach*.12);
		const FVector Split = Center + D*(Reach*.71) - Side*(Reach*.018);
		Trace(Center+D*(Reach*.05),Joint,Z,3.f,HueColor,A*.68f);
		Trace(Joint,Split,Z,4.f,HueColor,A*.82f);
		Trace(Split,Center+D*Reach,Z,3.f,Rim,A*.56f);
		Trace(Split,Split+(D+Side)*(Reach*.13),Z,2.f,HueColor,A*.7f);
	}
}
}
