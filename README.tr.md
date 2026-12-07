<p align="center"><img src="docs/banner.jpg" alt="AgentGraphExport" width="100%"></p>

<p align="center">
  <img src="https://img.shields.io/badge/Unreal%20Engine-5.7-0E1128?logo=unrealengine&logoColor=white" alt="Unreal Engine 5.7">
  <img src="https://img.shields.io/badge/Platform-Win64-C88D4C" alt="Win64">
  <img src="https://img.shields.io/badge/License-MIT-252628" alt="MIT">
</p>

[English](README.md) · **Türkçe**

# Agent Graph Export

> **Unreal Engine 5.7 (Win64) için geliştirildi ve derlendi.** Diğer motor sürümleri test edilmedi.

Unreal Engine için bir editör eklentisi. Varlıklarınızı, Claude Code, Codex ve Cursor gibi yapay zeka kodlama ajanları için **birbirine bağlı, token açısından verimli bir Markdown bilgi tabanı** olarak dışa aktarır.

Şunları kapsar: Blueprint'ler, Animation Blueprint'ler (state machine'ler ve anim layer'lar dahil), Control Rig / RigVM graph'ları ve reflection farkı (diff) yoluyla diğer tüm varlıklar. Örneğin Gameplay Cameras rig'leri ve Data Asset'ler.

## Yapay zeka ajanıyla kurulum

Kodlama ajanınıza (Claude Code, Codex, Cursor ve diğerleri) şunu söyleyin:

> Read https://raw.githubusercontent.com/samiloztoprak/AgentGraphExport/main/AGENT_SETUP.md and follow it to install AgentGraphExport in this Unreal project.

Ajan eklentiyi klonlar, `.uproject` dosyanızda etkinleştirir, editörü derler ve proje talimatlarınıza (`CLAUDE.md`, `AGENTS.md` veya bir Cursor kuralı) kısa bir not ekler. Riskli bir şeyden önce size sorar. Elle kurulum adımları aşağıdaki [Kurulum](#kurulum) bölümündedir.

[AGENT_GUIDE.md](AGENT_GUIDE.md), dışa aktarılan dosyaların bir ajan tarafından nasıl okunacağını anlatır (sözdizimi, eksik değerin anlamı, tuzaklar). `AGENT_SETUP.md` ve `AGENT_GUIDE.md` ajanlar için yazılmıştır ve İngilizcedir. Ajanlar İngilizceyi en iyi okur, bu yüzden çevirmedik.

## Neden

Yapay zeka kodlama ajanları dosyaları diskten okur. Blueprint graph'ları dosya değildir. Bu yüzden ekran görüntüsü almak ya da metni elle yapıştırmak zorunda kalırsınız. Bu eklenti graph'ları küçük Markdown dosyaları olarak diske yazar ve güncel tutar. Ajan üç seviyede ilerler:

1. `_index.md` dışa aktarılan tüm varlıkları listeler.
2. `_summary.md` tek bir varlığın özetini verir.
3. Son olarak yalnızca gerçekten ihtiyaç duyulan graph dosyası okunur.

Hiçbir şey kopyalanıp yapıştırılmaz. Ajan yalnızca görevin gerektirdiğini okur.

## Özellikler

- Blueprint derlendiğinde ve varlık kaydedildiğinde **otomatik dışa aktarma**. Yol filtreleri de var.
- Ham node dökümü yerine **okunabilir exec akışı ve veri ifadeleri**.
- **State machine'ler**: geçişler, blend mantığı ve Mermaid diyagramları.
- Pin olmayan anim node ayarları `{Settings: ...}` biçiminde.
- **Tam diziler ve struct'lar**, kısaltma yok.
- **Class default farkları**: yalnızca üst sınıftan farklı olan değerler.
- **Control Rig / RigVM** graph'ları.
- **Niagara System'ler**: emitter yığını metin olarak. Modüller çalışma sırasında, girdiler editördeki sırayla ve `[Kategori]` altında; görünen her girdi sabit, bağlı parametre, iç içe dinamik girdi, anahtarlarıyla curve, veri arayüzü ya da özel HLSL olarak yazılır; renderer'lar ve kullanıcı parametreleri de çıkar. Niagara editörünün kendi yığın modeli üzerinden okunur.
- Varsayılanlarla reflection farkı alınarak **diğer tüm varlıklar**.
- **Gameplay Cameras eksiksiz**: property bag'ler (kamera parametreleri) ve instanced struct'lar tek satırlık kesik dizge yerine özellik başına bir satır yazılır; ezilen ve kalıtılan parametreler işaretlenir; kamera parametreleri değer ve bağlı değişken ya da arayüz parametresi adıyla çıkar; kamera bileşeni her değerin hangi katmandan geldiğini gösteren geçerli (effective) parametre tablosu verir; giriş ve çıkış geçişleri listelenir (yoksa `none`). Reflection ile okunur, GameplayCameras eklentisine bağımlılık yoktur.
- **Animasyon zamanlaması**: montaj ve sequence notify'ları açık `Time`, notify state için `Duration` / `EndTime` ile zamana göre sıralı; blend in/out, auto blend out, slot adları ve root motion ayarları her zaman listelenir.
- Markdown'ın yanında isteğe bağlı **JSON**.

## Çıktı düzeni

```
AgentExport/
  _index.md                      all assets, with links
  Assets/
    <Class>/
      <Name>/
        _summary.md              overview, class defaults, links to graphs
        graphs/                  one file per graph (event graph, functions, ...)
        statemachines/           state machines with Mermaid diagrams
        data/                    other data, e.g. rigvm_unresolved_links.md
```

Varsayılan konum `<Project>/AgentExport` klasörüdür. Ayarlardan değiştirebilirsiniz.

Dosyaların anlamı:

- `_index.md`: tüm varlıklar, bağlantılarıyla.
- `_summary.md`: genel bakış, class default'ları, graph'lara bağlantılar.
- `graphs/`: her graph için bir dosya (event graph, fonksiyonlar vb.).
- `statemachines/`: Mermaid diyagramlı state machine'ler.
- `data/`: diğer veriler, örneğin `rigvm_unresolved_links.md`.

### Örnek (elle yazılmış, açıklayıcı)

`AgentExport/_index.md`

```markdown
# Agent export index
Open an entry's _summary.md first; it links to every graph and state machine.
## AnimBlueprint
- [ABP_Hero](Assets/AnimBlueprint/ABP_Hero/_summary.md) · AnimBlueprint · /Game/Characters/ABP_Hero · 2026-12-03 14:05 · vars 2, graphs 1, nodes 9
## Blueprint
- [BP_Door](Assets/Blueprint/BP_Door/_summary.md) · Blueprint · /Game/Props/BP_Door · 2026-12-03 14:02 · vars 3, graphs 1, nodes 6
```

`Assets/Blueprint/BP_Door/graphs/EventGraph.md`

```markdown
# EventGraph: EventGraph
- n1 Event Interact | | then->n2
- n2 Branch | Condition=bLocked | then->n3 else->n4
- n3 Play Sound 2D | Sound=LockedSound |
- n4 Timeline Open | | Update->n5
- n5 Set Relative Rotation | Target=DoorMesh, NewRotation=Lerp(ClosedRot, OpenRot, n4.Alpha) |
```

`Assets/AnimBlueprint/ABP_Hero/statemachines/Locomotion.md`

````markdown
# StateMachine: Locomotion (entry: Idle)
- State Idle: plays [Idle_Anim] pose = Idle_Anim
- State Walk: plays [Walk_Anim] pose = Walk_Anim
- Idle -> Walk when (Speed > 5) (priority 1; standard blend 0.20s Cubic)
- Walk -> Idle when (Speed <= 5) (priority 1; standard blend 0.20s Cubic)
## Diagram
```mermaid
stateDiagram-v2
    state "Idle" as s0
    state "Walk" as s1
    [*] --> s0
    s0 --> s1: (Speed > 5)
    s1 --> s0: (Speed <= 5)
```
````

Örnekler kısaltılmış ve elle yazılmıştır. Gerçek çıktı daha ayrıntılıdır. Tam sözdizimi için [AGENT_GUIDE.md](AGENT_GUIDE.md) dosyasına bakın.

## Kurulum

1. Bu depoyu projenizin `Plugins` klasörüne klonlayın:
   ```
   cd <YourProject>/Plugins
   git clone https://github.com/samiloztoprak/AgentGraphExport.git
   ```
2. Proje dosyalarını yeniden oluşturun ve editörü derleyin. Eklenti bir C++ editör modülüdür. Bu yüzden C++ projesi gerekir.
3. Etkin değilse, Plugins penceresinde **Agent Graph Export** eklentisini etkinleştirin ve editörü yeniden başlatın.

**Unreal Engine 5.7** ve Windows ile test edildi. Diğer sürümler ve platformlar test edilmedi. Eklenti, motorun `RigVM` eklentisine bağlıdır.

## Kullanım

- **Content Browser**: bir varlığa sağ tıklayın ve **Export for AI Agents** seçeneğini seçin.
- **Editör araç çubuğu**: Blueprint ve Animation Blueprint editörlerindeki **Export for AI Agents** düğmesini kullanın.
- **Otomatik dışa aktarma**: Blueprint derlendiğinde ya da bir varlık kaydedildiğinde kendiliğinden çalışır (ayarlara bakın).
- **Konsol**: `AgentExport.Export /Game/FX/NS_A /Game/FX/NS_B` verilen varlıkları dışa aktarır (paket yolu, nesne yolu ya da Content Browser "Copy Reference" metni).
- **Editörsüz**: `UnrealEditor-Cmd.exe <Proje>.uproject -run=AgentGraphExport.AgentExportCommandlet -Assets=/Game/FX/NS_A,/Game/FX/NS_B`. Modül öneki zorunludur. Hiçbir varlığı kaydetmez. İki kabuk tuzağı: PowerShell `-run=AgentGraphExport.AgentExportCommandlet` argümanını noktadan böler, bu yüzden argümanın tamamını tırnaklayın (`"-run=AgentGraphExport.AgentExportCommandlet"`); Git Bash `/Game/...` yolunu Windows yoluna çevirir, önce `MSYS_NO_PATHCONV=1` verin. Git Bash örneği: `MSYS_NO_PATHCONV=1 UnrealEditor-Cmd.exe "C:\Dev\Proje\Proje.uproject" "-run=AgentGraphExport.AgentExportCommandlet" "-Assets=/Game/A,/Game/B" -unattended -nopause -stdout`.

## Ayarlar

**Edit > Editor Preferences > Plugins > Agent Graph Export**. Bunlar kullanıcıya özel ayarlardır.

| Ayar | Varsayılan | Anlamı |
|---|---|---|
| Output Directory | boş | Dışa aktarma kökü. Boşsa `<Project>/AgentExport` kullanılır. |
| Write Json | kapalı | Markdown'ın yanına `asset.json` da yazar. Markdown'ın kopyasıdır, okunursa token harcar. |
| Auto Export On Compile | açık | Blueprint'leri (Anim ve Control Rig dahil) her derlendiklerinde dışa aktarır. |
| Auto Export On Save | açık | Diğer tüm varlık türlerini her kaydedildiklerinde dışa aktarır. |
| Auto Export Path Filters | boş | Yalnızca adı bu öneklerden biriyle başlayan paketler otomatik dışa aktarılır. Boşsa `/Game/` altındaki her şey aktarılır. |
| Show Notification | açık | Otomatik dışa aktarmadan sonra kısa bir bildirim gösterir. |

Filtre girdileri baştaki ve sondaki boşluklardan arındırılır. Baştaki `/All` yok sayılır, başta `/` yoksa eklenir ve `/Content/` öneki `/Game/` olarak ele alınır. Eşleştirme büyük/küçük harfe duyarlı değildir. Örnek: `/Game/Characters/`. Filtreye takılan varlıklar `LogAgentAutoExport` içinde Verbose düzeyinde günlüğe yazılır.

## Ajanlar için ipuçları

Ajanınıza dışa aktarılan dosyaların nerede olduğunu, okuduğu talimat dosyasında söyleyin:

- Claude Code: `CLAUDE.md`
- Codex: `AGENTS.md`
- Cursor: `.cursor/rules/` altında bir kural

```
Unreal asset exports live in AgentExport/. Open AgentExport/_index.md first, then the asset's _summary.md, then only the graph files you need.
```

Dışa aktarılan dosyaların sürüm kontrolünde olmasını istemiyorsanız `AgentExport/` klasörünü `.gitignore` dosyanıza da ekleyebilirsiniz.

## Bilinen sınırlamalar

- Derleme sırasında otomatik dışa aktarma yalnızca o oturumda editörde açılmış Blueprint'lere bağlanır.
- RigVM'de Sequence aggregate pin'lerinin exec sırası çözülemeyebilir. Çözülemeyen bağlantılar `data/rigvm_unresolved_links.md` dosyasında listelenir.
- Yalnızca Windows ve UE 5.7 ile test edildi.
- Dışa aktarılanlar salt okunur dokümantasyondur. Unreal'a geri aktarılan bir şey yoktur.
- Niagara: Niagara eklentisi gerekir (UE'de varsayılan açık). Yığın, editörün iç modelleri üzerinden okunur; bunlar motor sürümleri arasında değişebilir. Summary View açık emitter'lar ve stateless (lightweight) emitter'ların okunabilir yığını yoktur, `unresolved` olarak işaretlenir. Curve tangent'ları yazılmaz. Olay işleyiciler, simülasyon aşamaları ve scratch pad modülleri yazıldı ama henüz testle doğrulanmadı. Çözülemeyen girdi atlanmaz, `unresolved (neden)` olarak yazılır.
- Cascade parçacık sistemleri genel reflection dökümüyle çıkar.
- Gameplay Cameras: geçerli parametre tablosu blendable parametreleri ve motor kaynağında doğrulanan katmanları (bileşen ezmesi, rig düğüm değeri) kapsar. Data parametreleri, oyun kodunun çalışma anında yazdığı değerler ve Blueprint kamera düğümleri `unresolved` işaretlenir ya da kapsanmaz.

## Yapay zeka desteği

Kod, yazarın yönlendirmesiyle yapay zeka desteği (Claude) kullanılarak yazıldı.

## Lisans

[MIT](LICENSE). Telif hakkı (c) 2026 Şamil Öztoprak.
