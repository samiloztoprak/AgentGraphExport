# RigGraph: CR_Silo_WeaponAim (duvar: geri çek + kaldır)
## Forwards Solve
- t1 = Get Transform(Item=(Type=Bone,Name="hand_r"), Space=GlobalSpace, Initial=False)
- t2 = Break Transform(t1)
- t3 = Unit(Subtract(AimTarget, t2.Translation))
- t5 = Get Transform(Item=(Type=Bone,Name="lowerarm_r"), Space=GlobalSpace, Initial=False)
- n1: Forwards Solve() | Execute-> n2
- n2: Aim(Item=(Type=Bone,Name="hand_r")) | Execute-> n3
- n3: Basic IK(ItemA=(Type=Bone,Name="upperarm_r"), ItemB=(Type=Bone,Name="lowerarm_r"), EffectorItem=(Type=Bone,Name="hand_r"), Effector=(Translation=Subtract(t2.Translation, Scale(Value=t3, Factor=PullDistance)), Rotation=Multiply(From Axis And Angle(Axis=Unit(Cross(t3, (X=0,Y=0,Z=1))), Angle=Radians(Multiply(RaiseAlpha, RaiseAngle))), t2.Rotation), Scale3D=(X=1,Y=1,Z=1)), PrimaryAxis=(X=-1,Y=0,Z=0), SecondaryAxisWeight=0, PoleVector=Break Transform(t5).Translation, PoleVectorKind=Location, Weight=1) |

# Variables
- AimTarget: Vector = (X=0,Y=0,Z=0)
- PullDistance: double = 0
- RaiseAlpha: double = 0
- RaiseAngle: double = 45

# Lesson
## Step: Yeni değişkenler
why: CR_Silo_WeaponAim'e üç değişken ekle, üçünün de göz ikonu açık olsun. AimTarget zaten var. PullDistance: elin ne kadar geri çekileceği (cm). RaiseAlpha: namlunun ne kadar kalkacağı (0-1). RaiseAngle: tam kalkınca açı (derece). Hepsi Float.
table: variables

## Step: Elin Aim'den sonraki hâli
why: Yeni bir Get Transform ekle (eskisini kullanma). Aim'den sonra çalışacağı için eli Aim'in döndürdüğü hâliyle okur. Sonra Break Transform ile parçala.
nodes: t1, t2
set: Get Transform › Item: Type = Bone, Name = hand_r
set: Get Transform › Space = Global Space

## Step: Nişan yönü
why: Elden hedefe giden yön. Hem geri çekme hem de kaldırma ekseni bunu kullanır.
nodes: t3/*

## Step: Dirsek konumu
why: Basic IK dirseği nereye bükeceğini bilmek ister. Şu anki dirsek konumunu veriyoruz, böylece kol bugünkü düzleminde bükülür, dirsek ters dönmez.
nodes: t5, n3/Break Transform
set: İkinci Get Transform › Item: Type = Bone, Name = lowerarm_r
set: Space = Global Space

## Step: Basic IK
why: Sağ kolu (upperarm_r, lowerarm_r, hand_r) eli yeni yere götürecek şekilde büker. Hierarchy kategorisindeki Basic IK'yi seç (açıklaması TwoBone,IK). Effector pinini oktan açıp Translation ve Rotation alt pinlerine kablo bağla. Aim'in Execute çıkışını Basic IK'nin Execute girişine bağla.
nodes: n3/*, n3
set: ItemA = upperarm_r, ItemB = lowerarm_r, Effector Item = hand_r (hepsi Bone)
set: Primary Axis = -1, 0, 0 (önce Rig Hierarchy'de lowerarm_r'yi seç, Initial Local Translation X negatifse -1; pozitifse 1, 0, 0 yap)
set: Secondary Axis Weight = 0
set: Pole Vector Kind = Location
set: Weight = 1
note: Önizleme testi: PullDistance'ı 20 yap, el göğse doğru gelmeli; RaiseAlpha'yı 1 yap, namlu yukarı kalkmalı. Namlu aşağı iniyorsa Cross'un A ve B girişlerini yer değiştir. Kol garip dönüyorsa Primary Axis'in işaretini çevir. Testten sonra PullDistance ve RaiseAlpha'yı 0'a al.

## Step: ABP_Silo'ya bağla
why: Control Rig node'unda yeni üç değişkenin kutusunu işaretle, pin olarak çıksınlar. PullDistance ← Wall Pull Distance, RaiseAlpha ← Wall Raise Alpha, RaiseAngle ← Wall Raise Angle (Show Inherited Variables). Compile, Save. Test: nişan al, duvara yürü, silo.Debug.WallBlock 1.
