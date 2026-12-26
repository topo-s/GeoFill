# GeoFill 0.5.0

Plugin pentru CloudCompare 2.14.beta · Windows x64 · C++17 · Qt 6 · GPL-3.0-or-later

Autor **Adrian Mihai Stremțan**. [Descărcări](https://github.com/topo-s/GeoFill/releases) · [Cod sursă](https://github.com/topo-s/GeoFill)

## Reducerea zgomotului pe pereți în 0.5.0

1. Selectează un nor XYZ original și deschide **Plugins → GeoFill → Denoise walls**. Pentru prima probă folosește un decupaj cu o fațadă și un colț. Pentru extragerea liniilor și colțurilor există în continuare comanda separată **Walls, lines and corners**.
2. Pentru date în metri cu axa Z verticală pornește cu valorile implicite din tabel. Parametrii de distanță se exprimă în unitățile norului. Pentru o scanare înclinată introdu componentele direcției verticale în sistemul XYZ al norului. Filtrul normalizează vectorul fără să rotească datele.
3. Lasă **Before / After and RMS report** activ. În dreapta, punctele portocalii au fost deplasate în 3D, inclusiv perpendicular pe vederea curentă. Debifează **Moved points in orange (3D)** pentru comparația la culoare identică. Marcajul este disponibil la filtrarea pereților și la Denoise 3D, unde corespondența punctelor este cunoscută.
4. Rezultatul este un nor XYZ separat cu Global Shift și Global Scale păstrate. Câmpul scalar **GeoFill movement** arată deplasarea 3D. Originalul rămâne în DB Tree cu atributele sale. Anularea în timpul calculului nu adaugă un nor parțial.

| Parametru | Implicit | Rol |
|---|---:|---|
| Cell size | 0,10 | Latura celulei de analiză. Vecinătățile au câte 3 și 5 celule pe axă. |
| Up vector | 0, 0, 1 | Normala unui perete acceptat trebuie să fie aproape perpendiculară pe această direcție. |
| Max movement | 0,010 | Limita 3D per punct, cel mult 15% din latura celulei. |
| Strength | 0,75 | Fracția din distanța la plan, înainte de limitare. |
| CPU threads | Auto | Numărul maxim de fire pentru analiza celulelor. |

Protecția muchiilor este permanent activă. Filtrul compară normalele la două scări, cere sprijin în opt sectoare și respinge zonele cu două straturi distincte detectate. Punctele din afara zonelor acceptate rămân pe loc. Corecția scade progresiv la zero între 25% și 40% din latura celulei. Un gard sau o ușă cu geometrie de perete poate fi filtrată. Verifică detaliile fine și muchiile în secțiuni înainte de utilizare.

**Save RMS CSV** include numărul de puncte deplasate, deplasarea maximă și RMS, setările și suportul planelor. RMS de ajustare folosește aceleași plane estimate din sursă și aceleași puncte eligibile înainte și după rotunjirea XYZ. Valoarea descrie dispersia locală. Precizia absolută necesită o referință externă.

## Primul test pe o clădire

1. Deschide **examples/walls.xyz** ca ASCII cu X, Y, Z în metri. Pe un proiect real, selectează un decupaj cu pereți sau o secțiune orizontală la o singură cotă. Pentru regenerarea contururilor pornește din datele originale.
2. Selectează norul în DB Tree și alege **Plugins → GeoFill → Walls, lines and corners**. Lasă valorile implicite pentru exemplu. Verifică dacă vezi patru segmente și un colț. Deschiderile trebuie să rămână libere.
3. Cu rotița mouse-ului mărești simultan cele două vederi. Trage imaginea cu butonul stâng. În XY poți ascunde liniile verzi și colțurile portocalii ca să vezi doar punctele.
4. **Save RMS CSV** salvează indicatorii pe perete și coordonatele globale ale capetelor. **Save DXF** scrie LINE pe GF_WALLS și POINT pe GF_CORNERS în coordonate globale. Se aplică Global Shift și Global Scale, fără inversarea axelor sau transformare de sistem. Desenul R12 este în unitățile sursei. Toate entitățile sunt la mediana Z a eșantionului, o cotă de reprezentare.
5. **Add to DB Tree** adaugă un grup cu polilinii, colțuri estimate și norul XYZ ajustat. **Cancel** lasă baza de date neschimbată. Fișierele exportate anterior rămân salvate.

## Setări pentru pereți

| Parametru | Valoare implicită | Semnificație |
| --- | ---: | --- |
| Plane tolerance | 0,015 | Distanța perpendiculară admisă pentru asocierea la un perete |
| Min segment length | 0,50 | Lungimea minimă la detecție |
| Split at gaps larger than | 0,20 | Separă întreruperile din punctele de sprijin |
| Max corner extension | 0,08 | Ajustarea maximă a unui capăt pentru intersecții. 0 dezactivează colțurile |
| Min support in sample | 35 | Puncte necesare în eșantionul de detecție |
| Max segments | 16 | Numărul maxim de segmente căutate |
| Projection strength | 0,75 | Fracția din corecția XY. Setează 0 pentru extragere fără mutarea punctelor |
| Max XY movement | 0,010 | Corecțiile peste acest prag se resping integral |

Detecția RANSAC în XY folosește până la 40.000 de puncte eșantionate reproductibil, urmată de ajustare ortogonală pe segmente conectate. Modelul presupune pereți verticali, cu Z vertical. Cortinele de vegetație, pardoselile, mobilierul și pereții înclinați pot genera interpretări greșite. Un decupaj local reduce aceste riscuri. Nu folosi planul unui întreg cartier pentru o singură fațadă.

Colțurile sunt intersecții ale planelor verticale în proiecție XY. Cer un unghi de cel puțin 30° între direcțiile neorientate și intervale de înălțime compatibile. Fiecare capăt participă cel mult o dată și poate fi prelungit sau retras cu cel mult 25% din segment și în limita setată. Punctele din zona comună a două plane rămân pe loc cu protecția activă. Proiecția verifică toate punctele selectate. Z rămâne fix. Limita deplasării punctelor și extinderea segmentelor sunt independente. Nu se impun unghiuri de 90°.

## Filtrare 3D și control

- **Denoise 3D → Edge preservation** verifică orientarea normalelor la raza nominală și la 60% din aceasta. Cu suficienți vecini, o diferență peste 15° sau un plan interior instabil blochează corecția. Modul adaptiv permite o estimare mai locală numai dacă direcțiile rămân compatibile. Debifează protecția pentru comportamentul 0.3.0.
- **Before / After and RMS report** deschide comparația după filtrare. Norul filtrat există deja în DB Tree. Poți selecta și două entități de tip nor, apoi **Plugins → GeoFill → Before / After**. Verifică numele celor două surse. Vederile XY, XZ și YZ folosesc coordonate globale, aceeași scară și același punct de afișare. Previzualizarea afișează maximum 250.000 de puncte per vedere. Pentru detalii fine decupează zona înainte de prelucrare.
- RMS înainte și după se calculează pe aceleași puncte față de aceleași plane estimate din sursă. La Denoise 3D planele sunt locale. La Walls sunt verticale și limitate la segmentele detectate. Punctele fără model valid nu intră în RMS de ajustare. Verifică numărul de puncte asociate. RMS al deplasării descrie cât au fost mutate punctele. O reducere a reziduurilor nu validează precizia absolută. Controlează colțurile din teren înainte de utilizare cadastrală.

## Instalare Windows

Închide CloudCompare. Păstrează DLL-ul anterior în afara directorului plugins și copiază noul GeoFill.dll acolo. Redeschide aplicația și verifică titlul GeoFill 0.5.0 în Denoise 3D. Compilarea vizează Qt 6.8.3, MSVC 2022 x64 și revizia CloudCompare menționată mai jos. Verifică întâi un nor de probă.


## Procesarea pe blocuri introdusă în 0.3.0

- **Denoise 3D** acceptă direct nori cu peste 2 milioane de puncte. IDW are în continuare o limită separată de 4 milioane de celule.
- **CPU threads → Auto** folosește până la numărul de procesoare logice raportate sistemului, în limita blocurilor disponibile. Poți alege manual un număr mai mic. Indexarea și crearea norului final sunt secvențiale.
- Fereastra arată faza, procentul, punctele, blocurile, firele din etapa de filtrare, timpul, memoria rezidentă a procesului CloudCompare și vârful eșantionat. Pe Windows și Linux apare și memoria disponibilă în sistem. Memoria procesului include norii deja încărcați. Vârful poate omite alocările foarte scurte.
- **Cancel**, Esc sau închiderea ferestrei solicită oprirea. Programul așteaptă terminarea lucrului deja început și elimină rezultatul temporar. Alocările mari și calculul final al intervalului câmpului scalar pot întârzia răspunsul. La succes, consola raportează durata totală și numărul punctelor deplasate.
- Fiecare bloc are 16 celule pe axă, cu o margine suplimentară de o celulă în toate direcțiile. Pentru raza de 6 cm, latura interioară este de 96 cm și marginea de 6 cm. Folosim doar punctele originale la calcul. Un singur bloc scrie fiecare rezultat, la indicele inițial. Cele 27 de celule de căutare includ vecinii de peste muchiile și colțurile blocurilor.
- Procesarea folosește memoria RAM. Nu există un prag universal de puncte acceptat pe toate sistemele. Pe lângă norul inițial sunt necesare un tampon XYZ, indicii distribuiți pe blocuri cu suprapunere, apoi un nor de ieșire și un câmp de deplasare. Pe date rare sau fragmentate, numărul de blocuri poate crește mult. Limita de adresare a indicilor este de 32 de biți. Salvează proiectul înainte de o prelucrare mare.

### Testele de performanță ale versiunii 0.3.0

Testul de suprapunere compară rezultatele pentru cinci lățimi de bloc, unul și patru fire, în Fast și Adaptive, cu o referință care verifică toate perechile de puncte. Se testează inclusiv anularea în timpul indexării și al filtrării, erorile din firele de execuție, ordinea și unicitatea scrierilor.

| Puncte generate | Fire | Timp măsurat | Vârf RAM eșantionat |
| ---: | ---: | ---: | ---: |
| 2.100.001 | 1 | 2,36 s | 58 MiB |
| 2.100.001 | 9 | 0,68 s | 60 MiB |
| 50.000.000 | 9 | 16,61 s | 1.333 MiB |
| 100.000.000 | 9 | 25,27 s | 2.663 MiB |

O rulare per configurație, pe Linux, GCC -O3. Testul generează o suprafață regulată la citire și reține ieșirea XYZ compactă. Include indexarea și filtrarea. Nu include încărcarea norului real în RAM, interfața Qt, câmpul de deplasare sau randarea. Valorile sunt orientative pentru acest test. Densitatea, geometria, procesorul și memoria disponibilă influențează durata pe date reale.

![Profil sintetic comparat înainte și după filtrare](examples/profile.png)

## Test rapid, chiar înainte de compilare

Deschide din examples fișierele step.xyz (original), fast.xyz și adaptive.xyz ca ASCII, coloanele X Y Z. Selectează vederea de-a lungul axei Y, cu Z vertical. Activează pe rând fiecare nor în DB Tree. Toate au aceeași poziție și 20.100 de puncte. Testul definește o treaptă de 20 cm, puncte la 1 cm și zgomot gaussian cu abaterea standard de 3 mm perpendicular pe fiecare față.

| Mod | RMS 3D pe fețe | RMS 3D lângă muchii | Timp median în 0.2.0 |
| --- | ---: | ---: | ---: |
| Original | 2,991 mm | 3,012 mm | — |
| Fast | 1,001 mm | 3,012 mm | 19,1 ms |
| Adaptive | 0,833 mm | 2,718 mm | 22,7 ms |

RMS este rădăcina mediei distanțelor 3D la pătrat față de pozițiile ideale corespunzătoare. Zona muchiilor include câte trei intervale de eșantionare de fiecare parte a fiecărui colț. Timpii de pe profil sunt cei din versiunea 0.2.0, medianele a cinci rulări locale GCC -O3, patru fire OpenMP, incluzând indexarea și filtrarea, fără import sau afișare. Datele au densitate regulată și nu simulează toate erorile de scanare. Verifică precizia pe date proprii.

## Cum folosești filtrul după compilare

Selectează un singur nor în DB Tree. Deschide **Plugins → GeoFill → Denoise 3D**. Pentru a reproduce testul în metri, încarcă step.xyz și păstrează valorile implicite.

| Control | Test | Semnificație |
| --- | ---: | --- |
| 3D radius | 0,060 m | Raza sferei în care se caută vecinii |
| Max movement | 0,010 m | Deplasările mai mari se resping integral |
| Strength | 0,75 | Fracția din distanța semnată spre planul local |
| Max eigenvalue ratio | 0,08 | Prag mai mic pentru o selecție mai strictă a suprafețelor plane |
| Min neighbours | 12 | Vecinii necesari, fără punctul curent |
| Retry on a smaller radius near edges | bifat | Adaptive repetă testul de plan la 60% din rază dacă primul eșuează. Debifat înseamnă Fast |

Filtrul calculează prin PCA normala unui plan local 3D și respinge vecinătățile aproape liniare sau prea puțin plane. Când nu găsește un plan acceptabil, punctul rămâne nemișcat. Nu forțează unghiuri drepte. Suprafețele apropiate, curbele, pereții subțiri și norii cu erori de aliniere cer inspecție. Filtrul poate deplasa X, Y și Z. Nu aplică o corecție de traiectorie SLAM.

Rezultatul păstrează ordinea și numărul punctelor. Câmpul **GeoFill movement** arată deplasarea 3D în unitățile norului, fără a evalua precizia. Ascunde sursa pentru a vedea rezultatul. Culorile, normalele și câmpurile originale precum intensitatea sau clasificarea rămân în sursă. Rezultatul este un nor XYZ derivat, cu propriul câmp de deplasare. Pentru măsurători păstrează mereu originalul și verifică secțiuni transversale și puncte independente. Un profil mai subțire nu dovedește o precizie absolută mai bună.

Punctele cu peste 4.096 candidați în cele 27 de celule ale indexului rămân nemișcate. Redu raza dacă vecinătățile sunt prea dense. Pentru procesare pe bucăți folosește o suprapunere cel puțin egală cu raza și păstrează numai centrul fiecărei bucăți. Verifică în consolă numărul de puncte deplasate și timpul.

## 1. Verifică și compilează prin GitHub Actions

- Fluxul Windows compilează automat pluginul la modificările publicate pe ramura main. Testele independente se pot rula cu comenzile de la final.
- **Actions → GeoFill Windows → Run workflow → main → Run workflow** pornește manual compilarea pluginului. Dacă reușește, găsești DLL-ul în secțiunea **Artifacts** a execuției. Pentru a vedea butonul, fluxul trebuie să existe pe ramura implicită, cu Actions activat.
- Fluxul Windows folosește MSVC 2022 x64, Qt 6.8.3 și revizia CloudCompare indicată mai jos. Rezultatul este pentru testare. Un DLL nu include aplicația și nu are compatibilitate garantată cu alte builduri 2.14.beta. Pentru un test local reproductibil, compilează aplicația și pluginul împreună conform secțiunii 2.

## 2. Compilează local pe Windows x64

1. Instalează Git, **Visual Studio 2022** cu **Desktop development with C++**, MSVC v143 și Windows SDK, **CMake** (de exemplu 3.31) în PATH și **Qt 6.8.3 MSVC 2022 64-bit**, inclusiv Qt SVG, Qt Tools și utilitarele de instalare. Alege kitul MSVC x64.
2. Deschide PowerShell în directorul proiectului. Verifică scriptul build.ps1. Adaptează calea la directorul care conține bin și lib din Qt.
3. Rulează următoarele comenzi din rădăcina GeoFill.

```powershell
git --version
cmake --version
.\build.ps1 -QtRoot 'C:\Qt\6.8.3\msvc2022_64'
.\work\install\CloudCompare\CloudCompare.exe
```

La prima rulare ai nevoie de internet și spațiu liber pentru surse, submodule și compilare. Scriptul descarcă [revizia din 30 noiembrie 2026](https://github.com/CloudCompare/CloudCompare/commit/4ae45f25db668da301c77ac6456909683d30ff55) în work/cc. Copiază sursele GeoFill în plugins/private/GeoFill și setează PLUGIN_STANDARD_GEOFILL=ON. CMake detectează acest subdirector automat. Denumirea private este convenția de pe disc a CloudCompare și nu controlează vizibilitatea pe GitHub. Scriptul instalează separat în work/install și nu modifică aplicația deja instalată.

Editează sursele din rădăcina GeoFill. Scriptul rescrie copia de lucru din work/cc/plugins/private/GeoFill la fiecare rulare. Închide aplicația de test înainte de recompilare. Dacă se întrerupe descărcarea inițială, redenumește directorul work și reia. Pentru a compila doar DLL-ul poți adăuga opțiunea -PluginOnly. Dacă pluginul nu apare, verifică **Help → About plugins** și consola la pornire. Testează întâi aplicația din work/install. Compilarea minimală nu activează toate modulele opționale de import precum LAS/LAZ.

## 3. Test suplimentar pentru completarea golurilor IDW

1. Deschide examples/test.xyz ca fișier ASCII cu coloanele X, Y, Z. Cele 24 de puncte formează o grilă 5 × 5 cu centrul lipsă.
2. Selectează doar norul, apoi **Plugins → GeoFill → Fill DTM gaps (IDW)**.
3. Introdu valorile de mai jos. Pentru acest test schimbă pasul implicit de la 0,10 la **1,00**.

| Parametru | Valoare de test | Ce controlează |
| --- | ---: | --- |
| Grid step | 1,00 | Distanța între centre în unitățile norului |
| Search radius | 3 | Raza circulară în celule |
| Max hole area | 9 | Numărul maxim de celule dintr-un gol |
| Max local Z range | 0,50 | Diferența admisă între cea mai mare și cea mai mică medie Z din vecinătate |

4. Apasă OK. Așteaptă un singur punct estimat la **X = 2, Y = 2, Z ≈ 100,06**, într-un nor separat. Verifică valoarea cu Point Picking și numărul inițial de 24 de puncte.
5. Pentru date Stereo 70 folosește Global Shift la import pentru a reduce pierderea de precizie. Verifică poziția și scara prin export înainte de folosirea pe proiecte reale.

## Cum se calculează IDW

- Introdu un singur nor deja aliniat, curățat și clasificat ca teren, cu Z vertical. GeoFill nu aliniază senzorii și nu clasifică terenul.
- Grila pornește la min X și min Y, considerate centrul primei celule. Fiecare observație se atribuie centrului cel mai apropiat. Fiecare celulă ocupată contribuie o singură dată cu media Z.
- Golurile sunt grupate după cei opt vecini. Orice gol conectat la margine, inclusiv pe diagonală, este exclus. Limita totală este 4 milioane de celule. La pas de 0,04 m o grilă de 2.000 × 2.000 acoperă aproximativ 80 × 80 m. Procesarea este sincronă și poate bloca temporar interfața.
- Estimarea Z folosește media ponderată cu 1/d², pentru distanțele dintre centrele celulelor. Sunt necesare cel puțin trei celule ocupate în rază. Dacă o celulă nu are suport suficient sau depășește pragul Z, se omite întregul gol. Estimările nu se reutilizează ca observații.
- Un gol închis poate corespunde unei clădiri, unei rigole sau unei rupturi de pantă. IDW poate netezi aceste forme. Trei vecini nu garantează suport pe toate direcțiile. Păstrează punctele estimate distincte de măsurători. Pentru validare pe teren, elimină temporar porțiuni cu cote cunoscute și compară predicțiile cu măsurătorile. La decupare, verifică marginile și alinierea grilelor.

## Dezvoltare și contribuții

Survey.h conține detecția și exportul. Inspect.h conține previzualizarea. Denoise.h conține filtrul 3D. Grid.h conține interpolarea IDW. GeoFill.cpp și GeoFill.h gestionează interfața. CMakeLists.txt, GeoFill.qrc și info.json înregistrează pluginul. Pentru test local cu GCC rulează din rădăcina proiectului pe Linux sau WSL.

```bash
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O3 -pthread tests/wall_filter.cpp -o /tmp/geofill-wall-filter
/tmp/geofill-wall-filter
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O2 tests/grid.cpp -o /tmp/geofill-test
/tmp/geofill-test
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O3 -pthread tests/edges.cpp -o /tmp/geofill-edges
/tmp/geofill-edges
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O3 -pthread tests/blocks.cpp -o /tmp/geofill-blocks
/tmp/geofill-blocks
/tmp/geofill-blocks 2100001 1
/tmp/geofill-blocks 2100001
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O3 -pthread tests/survey.cpp -o /tmp/geofill-survey
/tmp/geofill-survey
```

Pentru contribuții, deschide un issue cu versiunea, parametrii și un exemplu sintetic. Trimite modificările prin pull request cu un test pentru fiecare caz nou. Pentru o versiune publică binară verifică încărcarea, testul XYZ și exportul cu Global Shift. Atașează la Release sursele corespunzătoare, instrucțiunile, licența și versiunile exacte de compilare.

**Licență** — GNU GPL v3 sau orice versiune ulterioară. Vezi LICENSE. Proiect independent de echipa CloudCompare.

[Instrucțiunile de compilare CloudCompare](https://github.com/CloudCompare/CloudCompare/blob/4ae45f25db668da301c77ac6456909683d30ff55/BUILD.md) · [Exemplu oficial](https://github.com/CloudCompare/CloudCompare/tree/4ae45f25db668da301c77ac6456909683d30ff55/plugins/example/ExamplePlugin) · [Publicarea prin GitHub CLI](https://docs.github.com/en/migrations/importing-source-code/using-the-command-line-to-import-source-code/adding-locally-hosted-code-to-github)
