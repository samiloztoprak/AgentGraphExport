# RigGraph: CR_Silo_LadderIK
## Forwards Solve
- t1 = Get Transform(Item=(Type=Bone,Name="hand_l"), Space=GlobalSpace, Initial=False)
- t2 = Get Transform(Item=(Type=Bone,Name="lowerarm_l"), Space=GlobalSpace, Initial=False)
- t3 = Get Transform(Item=(Type=Bone,Name="hand_r"), Space=GlobalSpace, Initial=False)
- t4 = Get Transform(Item=(Type=Bone,Name="lowerarm_r"), Space=GlobalSpace, Initial=False)
- t5 = Get Transform(Item=(Type=Bone,Name="foot_l"), Space=GlobalSpace, Initial=False)
- t6 = Get Transform(Item=(Type=Bone,Name="ball_l"), Space=GlobalSpace, Initial=False)
- t7 = Get Transform(Item=(Type=Bone,Name="calf_l"), Space=GlobalSpace, Initial=False)
- t8 = Get Transform(Item=(Type=Bone,Name="foot_r"), Space=GlobalSpace, Initial=False)
- t9 = Get Transform(Item=(Type=Bone,Name="ball_r"), Space=GlobalSpace, Initial=False)
- t10 = Get Transform(Item=(Type=Bone,Name="calf_r"), Space=GlobalSpace, Initial=False)
- n1: Forwards Solve() | Execute-> n2
- n2: Basic IK(Item A=(Type=Bone,Name="upperarm_l"), Item B=(Type=Bone,Name="lowerarm_l"), Effector Item=(Type=Bone,Name="hand_l"), Effector=(Translation=HandLTarget, Rotation=Break Transform(t1).Rotation, Scale3D=(X=1,Y=1,Z=1)), Primary Axis=(X=1,Y=0,Z=0), Secondary Axis Weight=0, Pole Vector=Break Transform(t2).Translation, Pole Vector Kind=Location, Weight=HandLAlpha) | Execute-> n3
- n3: Basic IK(Item A=(Type=Bone,Name="upperarm_r"), Item B=(Type=Bone,Name="lowerarm_r"), Effector Item=(Type=Bone,Name="hand_r"), Effector=(Translation=HandRTarget, Rotation=Break Transform(t3).Rotation, Scale3D=(X=1,Y=1,Z=1)), Primary Axis=(X=-1,Y=0,Z=0), Secondary Axis Weight=0, Pole Vector=Break Transform(t4).Translation, Pole Vector Kind=Location, Weight=HandRAlpha) | Execute-> n4
- n4: Basic IK(Item A=(Type=Bone,Name="thigh_l"), Item B=(Type=Bone,Name="calf_l"), Effector Item=(Type=Bone,Name="foot_l"), Effector=(Translation=Subtract(FootLTarget, Subtract(Break Transform(t6).Translation, Break Transform(t5).Translation)), Rotation=Break Transform(t5).Rotation, Scale3D=(X=1,Y=1,Z=1)), Primary Axis=(X=-1,Y=0,Z=0), Secondary Axis Weight=0, Pole Vector=Break Transform(t7).Translation, Pole Vector Kind=Location, Weight=FootLAlpha) | Execute-> n5
- n5: Basic IK(Item A=(Type=Bone,Name="thigh_r"), Item B=(Type=Bone,Name="calf_r"), Effector Item=(Type=Bone,Name="foot_r"), Effector=(Translation=Subtract(FootRTarget, Subtract(Break Transform(t9).Translation, Break Transform(t8).Translation)), Rotation=Break Transform(t8).Rotation, Scale3D=(X=1,Y=1,Z=1)), Primary Axis=(X=1,Y=0,Z=0), Secondary Axis Weight=0, Pole Vector=Break Transform(t10).Translation, Pole Vector Kind=Location, Weight=FootRAlpha) |

# Variables
- HandLTarget: Vector = (X=0,Y=0,Z=0)
- HandRTarget: Vector = (X=0,Y=0,Z=0)
- FootLTarget: Vector = (X=0,Y=0,Z=0)
- FootRTarget: Vector = (X=0,Y=0,Z=0)
- HandLAlpha: double = 0
- HandRAlpha: double = 0
- FootLAlpha: double = 0
- FootRAlpha: double = 0

# Lesson
## Step: Asset ve değişkenler
why: SK_Mannequin'e sağ tık, Create, Control Rig. Adı CR_Silo_LadderIK, klasör /Game/Silo/Character/Animation. My Blueprint'te bu 8 değişkeni oluştur, hepsinin göz ikonu açık olsun (ABP'de pin olarak çıkmaları için). Hedefler Vector, alfalar Float, hepsi 0.
table: variables

## Step: Sol el: Basic IK
why: Sol kolu (upperarm_l, lowerarm_l, hand_l) eli HandLTarget'a götürecek şekilde büker. El kendi açısını korur (Effector Rotation = elin şu anki dönüşü). Dirsek bugünkü yönünde bükülsün diye pole olarak dirseğin şu anki konumu verilir. Weight = HandLAlpha: eğri 0 iken IK kapalı, 1 iken el tam basamakta. Effector pinini oktan açıp Translation ve Rotation alt pinlerine bağla. Forwards Solve'un Execute'unu bu Basic IK'ye bağla.
nodes: n2, n2/*
set: Item A = upperarm_l, Item B = lowerarm_l, Effector Item = hand_l (hepsi Bone)
set: Primary Axis = 1, 0, 0 (sol taraf)
set: Secondary Axis Weight = 0
set: Pole Vector Kind = Location

## Step: Sağ el: Basic IK
why: Aynısı sağ kol için. Sağ taraf kemiklerinde Primary Axis genelde ters işaretlidir (-1, 0, 0). Önizlemede kol aynalanmış gibi dönerse işareti çevir. Sol elin Basic IK'sinin Execute çıkışını buna bağla.
nodes: n3, n3/*
set: Item A = upperarm_r, Item B = lowerarm_r, Effector Item = hand_r
set: Primary Axis = -1, 0, 0 (ters dönerse 1, 0, 0)
set: Secondary Axis Weight = 0, Pole Vector Kind = Location

## Step: Sol ayak: Basic IK
why: İşaret ayak ucunun (ball) yeri; IK ise foot kemiğini taşır. Bu yüzden foot hedefi = FootLTarget - (ball - foot): animasyondaki ayak-ayak ucu farkı korunur, ayak ucu tam basamağa oturur. Pole = dizin şu anki konumu.
nodes: n4, n4/*
set: Item A = thigh_l, Item B = calf_l, Effector Item = foot_l
set: Primary Axis = -1, 0, 0 (UE5 Manny bacakları kolların tersi)
set: Secondary Axis Weight = 0, Pole Vector Kind = Location

## Step: Sağ ayak: Basic IK
why: Aynısı sağ bacak için. Compile, Save.
nodes: n5, n5/*
set: Item A = thigh_r, Item B = calf_r, Effector Item = foot_r
set: Primary Axis = 1, 0, 0
set: Secondary Axis Weight = 0, Pole Vector Kind = Location
note: Önizleme testi: HandLAlpha'yı 1, HandLTarget'ı elin biraz yukarısı yap; el oraya gitmeli, kol kopmamalı. Ters bükülürse Primary Axis işaretini çevir. Testten sonra alfaları 0'a al.

## Step: ABP_Silo'ya yerleştir
why: AnimGraph'ın en sonuna, DefaultSlot'tan SONRA (merdiven montajları DefaultSlot'ta oynadığı için IK onların üstüne gelmeli): Control Rig node'u, sınıf CR_Silo_LadderIK. Details'te 8 değişkenin kutusunu işaretle ve bağla: HandLTarget ← Ladder Hand L Target, HandRTarget ← Ladder Hand R Target, FootLTarget ← Ladder Foot L Target, FootRTarget ← Ladder Foot R Target, HandLAlpha ← Ladder Hand L Alpha, HandRAlpha ← Ladder Hand R Alpha, FootLAlpha ← Ladder Foot L Alpha, FootRAlpha ← Ladder Foot R Alpha. Node Alpha 1. Merdiven dışında alfalar 0 olduğu için başka bir koşul gerekmez. Compile, Save. Test: silo.Debug.Traversal 1, tırman; magenta çizgiler uzvun kilitlendiği işareti gösterir.
