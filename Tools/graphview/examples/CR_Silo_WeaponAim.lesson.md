# RigGraph: CR_Silo_WeaponAim
## Forwards Solve
- t1 = Get Transform(Item=(Type=Bone,Name="hand_r"), Space=GlobalSpace, Initial=False)
- t2 = Break Transform(t1)
- t3 = Transform Location(t1, MuzzleOffset)
- n1: Forwards Solve() | Execute-> n2
- n2: Aim(Item=(Type=Bone,Name="hand_r"), Primary=(Weight=1, Axis=MuzzleDir, Target=Subtract(AimTarget, Subtract(t3, t2.Translation)), Kind=Location), Secondary=(Weight=0), Weight=Multiply(Alpha, Clamp(Value=Divide(MaxAngle, Maximum(Degrees(Angle Between(Rotate Vector(t1, MuzzleDir), Unit(Subtract(AimTarget, t3)))), 0.001)), Minimum=0, Maximum=1))) |

# Variables
- AimTarget: Vector = (X=0.000000,Y=0.000000,Z=0.000000)
- MuzzleDir: Vector = (X=1.000000,Y=0.000000,Z=0.000000)
- MuzzleOffset: Vector = (X=0.000000,Y=0.000000,Z=0.000000)
- Alpha: double = 0
- MaxAngle: double = 10

# Lesson
## Step: Değişkenleri kontrol et
why: Bunlar zaten var. Sadece her birinin yanındaki göz ikonunun açık olduğundan emin ol. Göz kapalıysa değişken ABP'de pin olarak çıkmaz.
table: variables

## Step: Elin transformu
why: Elin şu anki yerini ve dönüşünü okuyoruz. Bu iki node sende zaten var. Sağ tık, adını yaz: Get Transform, Break.
nodes: t1, t2
set: Get Transform › Item: Type = Bone, Name = hand_r
set: Get Transform › Space = Global Space
set: Get Transform › Initial kapalı kalsın

## Step: Namlunun şu anki konumu
why: Elin transformuna namlu ofsetini ekleyip namlunun nerede olduğunu buluyoruz. Get Transform'un Transform çıkışından ikinci bir kablo çekebilirsin; bir çıkış birden fazla yere bağlanabilir. Ekle: Transform Location, MuzzleOffset (değişkeni sürükle, Get).
nodes: t3/*

## Step: Namlunun şu anki yönü
why: Namlunun elde hangi yöne baktığını dünya yönüne çeviriyoruz. Math › Transform altındaki Rotate Vector'u seç. Ekle: Rotate Vector, MuzzleDir (Get).
nodes: n2/Rotate Vector

## Step: Namlunun bakması gereken yön
why: Namludan hedefe giden yönü buluyoruz. Subtract'a önce Vector bağla, node kendiliğinden Vector olur. Ekle: Subtract, Unit, AimTarget (Get).
nodes: n2/Unit

## Step: Açı hatası (derece)
why: Namlunun şu anki yönü ile olması gereken yön arasındaki açı. Angle Between radyan verir, Degrees dereceye çevirir.
nodes: n2/Degrees

## Step: Ağırlık
why: Düzeltmeyi en çok MaxAngle derece ile sınırlıyoruz; Alpha nişan yokken hepsini kapatıyor. Sonuç Multiply'ın Result'ı. Ekle: Maximum, Divide, Clamp, Multiply, MaxAngle (Get), Alpha (Get).
nodes: n2/Multiply
set: Maximum › B = 0.001
set: Clamp › Minimum = 0
set: Clamp › Maximum = 1

## Step: Elin hedefi
why: Namlu elin biraz önünde. Hedefi namlu ile el arasındaki fark kadar geri çekiyoruz ki namlu hedefe baksın, el değil. İki Subtract daha ekle; AimTarget'ı ikinci kez sürükleyebilirsin.
nodes: n2/Subtract[1]

## Step: Aim node'u
why: Asıl işi yapan node bu; onsuz CR hiçbir şey yapmaz. Hierarchy kategorisindeki, açıklaması "Lookat" olan Aim'i seç. Primary ve Secondary satırlarını yanlarındaki okla aç. Ekle: Aim, MuzzleDir (Get).
nodes: n1, n2/*
set: Aim › Item: Type = Bone, Name = hand_r
set: Primary.Weight = 1
set: Primary.Kind = Location
set: Primary.Space boş kalsın
set: Secondary.Weight = 0 (varsayılanı 1, mutlaka değiştir)
set: Compile → Save
note: Önizleme testi: Alpha'nın varsayılanını geçici 1, AimTarget'ı 50, 0, 150 yap. El dönüyorsa grafik çalışıyor. Sonra Alpha'yı tekrar 0 yap.

## Step: ABP_Silo'ya yerleştir
why: spine_03 Transform Bone ile Two Bone IK arasındaki kabloyu kopar, araya üç node koy: Component To Local, Control Rig, Local To Component. ABP değişkenleri C++'tan geliyor; görünmüyorsa My Blueprint'teki dişli › Show Inherited Variables.
set: Control Rig node › Details › Control Rig Class = CR_Silo_WeaponAim
set: Aynı panelde 5 değişkenin yanındaki kutuyu işaretle (pin olarak çıkarlar)
set: Control Rig node'unun kendi Alpha'sı = 1
set: Compile → Save
note: Test: Play → nişan al → konsola silo.Debug.Aim 1 yaz. Macenta çizgi maviye oturmalı, Aim error 0–1° olmalı. 10° civarında takılıyorsa Class Defaults'ta Aim Align Max Angle = 15–20.
