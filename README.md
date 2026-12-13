# GeoFill

Plugin experimental pentru CloudCompare 2.14.beta · C++17 · Qt 6 · OpenMP opțional · GPL-3.0-or-later

**Denoise 3D** reduce zgomotul prin proiecție parțială pe plane locale. **Fill DTM gaps (IDW)** completează goluri mici într-o grilă de teren. Fiecare comandă creează un nor separat și păstrează Global Shift și Global Scale. Prelucrarea este o implementare independentă. Nu reproduce algoritmul unei alte persoane.

**Stadiu** — Algoritmii au fost testați separat în C++ pe date sintetice. Compilarea DLL pe Windows, fluxurile GitHub Actions și încărcarea în CloudCompare rămân de confirmat. Nu sunt incluse măsurători ale clienților.

![Profil sintetic comparat înainte și după filtrare](examples/profile.png)

## Test rapid, chiar înainte de compilare

Deschide din examples fișierele step.xyz (original), fast.xyz și adaptive.xyz ca ASCII, coloanele X Y Z. Selectează vederea de-a lungul axei Y, cu Z vertical. Activează pe rând fiecare nor în DB Tree. Toate au aceeași poziție și 20.100 de puncte. Testul definește o treaptă de 20 cm, puncte la 1 cm și zgomot gaussian cu abaterea standard de 3 mm perpendicular pe fiecare față.

| Mod | RMS 3D pe fețe | RMS 3D lângă muchii | Timp median |
| --- | ---: | ---: | ---: |
| Original | 2,991 mm | 3,012 mm | — |
| Fast | 1,001 mm | 3,012 mm | 19,1 ms |
| Adaptive | 0,833 mm | 2,718 mm | 22,7 ms |

RMS este rădăcina mediei distanțelor 3D la pătrat față de pozițiile ideale corespunzătoare. Zona muchiilor include câte trei intervale de eșantionare de fiecare parte a fiecărui colț. Timpii sunt medianele a cinci rulări locale GCC -O3, patru fire OpenMP, incluzând indexarea și filtrarea, fără import sau afișare. Datele au densitate regulată și nu simulează toate erorile de scanare. Verifică precizia pe date proprii.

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

Începe cu un decupaj mic. Comanda este sincronă, cu maximum 2 milioane de puncte. Punctele cu peste 4.096 candidați în cele 27 de celule ale indexului rămân nemișcate. Redu raza dacă vecinătățile sunt prea dense. Pentru procesare pe bucăți folosește o suprapunere cel puțin egală cu raza și păstrează numai centrul fiecărei bucăți. Verifică în consolă numărul de puncte deplasate și timpul.

## 1. Creează proiectul public pe GitHub

Ai nevoie de [Git](https://git-scm.com/download/win), [GitHub CLI](https://cli.github.com/) și un cont GitHub. Dezarhivează proiectul într-o cale scurtă, de exemplu D:\GeoFill. Deschide PowerShell în directorul care conține acest README. Înainte de publicare verifică lista fișierelor, numele și e-mailul Git folosite pentru commit. Păstrează datele clienților în afara proiectului.

```powershell
gh auth login
git init -b main
git add .github .gitignore CMakeLists.txt GeoFill.cpp GeoFill.h GeoFill.qrc Grid.h Denoise.h icon.svg info.json LICENSE README.md build.ps1 tests examples
git diff --cached --name-only
git commit -m "Initial GeoFill plugin for small DTM gaps"
gh repo create GeoFill --public --source=. --remote=origin --push
```

Ultima comandă publică fișierele pe contul autentificat. Dacă Git solicită identitatea autorului, configurează git config user.name și git config user.email în acest director înainte de commit. Dacă ai creat deja un proiect gol pe GitHub, înlocuiește doar ultima comandă cu cele de mai jos, după ce schimbi NUME_CONT.

```powershell
git remote add origin https://github.com/NUME_CONT/GeoFill.git
git push -u origin main
```

Poți folosi și [GitHub Desktop](https://desktop.github.com/). Creează un repository local GeoFill, copiază conținutul proiectului în el, inclusiv .github, fă primul commit și alege **Publish repository**. Debifează **Keep this code private** pentru publicare. Păstrează licența inclusă.

## 2. Verifică și compilează prin GitHub Actions

- **Actions → GeoFill tests** rulează la push și pull request. Verifică algoritmii Denoise 3D și IDW separat de interfața Qt.
- **Actions → GeoFill Windows → Run workflow → main → Run workflow** pornește manual compilarea pluginului. Dacă reușește, găsești DLL-ul în secțiunea **Artifacts** a execuției. Pentru a vedea butonul, fluxul trebuie să existe pe ramura implicită, cu Actions activat.
- Fluxul Windows folosește MSVC 2022 x64, Qt 6.8.3 și revizia CloudCompare indicată mai jos. Rezultatul este pentru testare. Un DLL nu include aplicația și nu are compatibilitate garantată cu alte builduri 2.14.beta. Pentru un test local reproductibil, compilează aplicația și pluginul împreună conform secțiunii 3.

## 3. Compilează local pe Windows x64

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

## 4. Test suplimentar pentru completarea golurilor IDW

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

Denoise.h conține filtrul 3D. Grid.h conține interpolarea IDW. GeoFill.cpp și GeoFill.h gestionează interfața. CMakeLists.txt, GeoFill.qrc și info.json înregistrează pluginul. Pentru test local cu GCC rulează din rădăcina proiectului pe Linux sau WSL.

```bash
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O2 tests/grid.cpp -o /tmp/geofill-test
/tmp/geofill-test
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -O3 -fopenmp tests/edges.cpp -o /tmp/geofill-edges
OMP_NUM_THREADS=4 /tmp/geofill-edges
```

Pentru contribuții, deschide un issue cu versiunea, parametrii și un exemplu sintetic. Trimite modificările prin pull request cu un test pentru fiecare caz nou. Pentru o primă versiune publică binară verifică încărcarea, testul XYZ și exportul cu Global Shift. Atașează la Release sursele corespunzătoare, instrucțiunile, licența și versiunile exacte de compilare.

**Licență** — GNU GPL v3 sau orice versiune ulterioară. Vezi LICENSE. Proiect independent de echipa CloudCompare.

[Instrucțiunile de compilare CloudCompare](https://github.com/CloudCompare/CloudCompare/blob/4ae45f25db668da301c77ac6456909683d30ff55/BUILD.md) · [Exemplu oficial](https://github.com/CloudCompare/CloudCompare/tree/4ae45f25db668da301c77ac6456909683d30ff55/plugins/example/ExamplePlugin) · [Publicarea prin GitHub CLI](https://docs.github.com/en/migrations/importing-source-code/using-the-command-line-to-import-source-code/adding-locally-hosted-code-to-github)
