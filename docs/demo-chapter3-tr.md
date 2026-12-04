# Üçüncü bölüm için sesli gösterim

Kayıttan önce mikrofonu seçip on saniyelik bir deneme kaydı alın. Kaydı dinleyerek sesin geldiğini kontrol edin. Aşağıdaki sırayla terminali, kaynak kodunu ve raporu gösterin.

## Kütüphaneler

```bash
./build/examples/bdb_sql_basics
./build/examples/rtree_basics
```

“Projede C++17 kullanıyorum. Berkeley DB kayıtları ve indeksleri tutuyor. SQL sorgularını SQLite ile çalıştırıyorum. R-tree için libspatialindex kullanıyorum. Python yalnızca sonuç dosyalarını HTML raporuna dönüştürüyor.

İlk küçük örnekte Berkeley DB içine `hotel1` anahtarıyla `Hotel A` değerini yazıp geri okuyorum. Ardından SQLite üzerinde üç kayıt arasından en düşük puanlı iki kaydı seçiyorum. Sonuç 2 ve 3 numaralı kayıtlar. İkinci örnek R-tree içine üç nokta ekliyor. Belirlediğim dikdörtgen içinde 1 ve 3 numaralı noktalar kalıyor. İki program da sonucu kontrol edip PASS yazıyor.”

Bu sırada `examples/bdb_sql_basics.cpp` içindeki `put`, `get` ve SQL sorgusunu; `examples/rtree_basics.cpp` içindeki `insertData` ve `intersectsWithQuery` çağrılarını açın.

## BBS nasıl çalışıyor

`src/algorithms.cpp` dosyasında `BerkeleyStorage` ve `NdSkylineStrategy` sınıflarını gösterin.

“Bu küçük R-tree örneği bellekte çalışıyor. Asıl deneyde ağacın düğümlerini Berkeley DB dosyasında saklıyorum. Bunun için libspatialindex'in storage manager arayüzünü kullandım. Kütüphanenin kendi kaynak kodunu değiştirmedim.

BBS en umut verici ağaç girişinden başlıyor. Bir bölgenin en küçük koordinatları bile daha önce bulunan bir Skyline noktası tarafından domine ediliyorsa o bölgeyi okumaya gerek kalmıyor. Bölge elenmezse alt düğüme iniyorum. Nokta elenmezse sonuç kümesine ekliyorum. Kuyruktan çıkarırken tekrar kontrol ediyorum, çünkü arada yeni Skyline noktaları bulunmuş olabilir.”

## Doğru sonucu gösterme

```bash
cat docs/measurements/dimensions/example/input.csv
cat docs/measurements/dimensions/example/bbs.csv
ctest --test-dir build --output-on-failure
```

“Bu örnekte altı kayıt var. Doğru Skyline 1, 2, 3 ve 5 numaralı kayıtlar. Dördüncü ve altıncı kayıtlar başka noktalar tarafından domine ediliyor. Birinci ve beşinci kayıtların koordinatları aynı ama kimlikleri farklı. Birbirlerinden kesin olarak daha iyi olmadıkları için ikisi de sonuçta kalıyor.

Yalnızca bu örneğe bakmıyorum. Çok boyutlu deneyde her sonucu bütün nokta çiftlerini karşılaştıran ayrı bir hesaplamayla kontrol ediyorum. Kontrol süresini BBS sorgu süresine katmıyorum. Testler boş veri, aynı koordinatlar ve farklı boyut sayılarını da kapsıyor.”

## Boyut sayısı ve I/O

`docs/measurements/dimensions/report.html` dosyasını tarayıcıda açın. Önce 20 000 kayıt satırlarını, sonra iki grafiği gösterin.

“Burada kayıt sayısını sabit tutup boyut sayısını artırıyorum. Aynı sekiz boyutlu verinin ilk iki, üç, dört, altı ve sekiz koordinatını kullanıyorum. Bütün boyutlarda küçük değer daha iyi.

20 bin kayıtta iki boyutlu Skyline 6 noktadan oluşuyor. Sekiz boyutta 3851 nokta kalıyor. Daha fazla nokta elenemediği için BBS daha çok karşılaştırma yapıyor ve daha çok ağaç düğümü ziyaret ediyor. Süre yaklaşık 0,087 milisaniyeden 60,297 milisaniyeye çıkıyor. Okunan veritabanı sayfası 11'den 941'e, ziyaret edilen ağaç düğümü ise 7'den 437'ye çıkıyor.

Ağaç düğümüyle veritabanı sayfası aynı şey değil. Düğüm kapasitesini 64 tuttum. Boyut arttıkça bir düğümde saklanan koordinatlar da artıyor ve düğüm birden fazla sayfaya yayılabiliyor. Bu yüzden iki sayacı ayrı gösteriyorum.

Sayfa okumalarını Berkeley DB'nin `st_page_in` sayacının farkıyla ölçüyorum. Sayfa boyutu 4096 bayt. Her sorguda veritabanı önbelleğini yeniden oluşturuyorum ama işletim sistemi önbelleği korunuyor. Yani bu değerler fiziksel SSD erişim sayısı değil. Tablodaki süreler üç tekrarın medyanı. İndeks kurma maliyeti aşağıdaki ayrı tabloda.”

## Kısa canlı çalıştırma

```bash
./run_dimensions.sh --sizes 1000 --dimensions 2,4,8 --repeats 3
```

“Bu komut yeni veri ve yeni sonuç klasörü oluşturuyor. Önce doğruluk testleri çalışıyor, ardından ölçümler yapılıyor. En sonda yeni HTML dosyasının yolu yazılıyor. GitHub deposunda kaynak kodu, kurulum açıklamaları, küçük kütüphane örnekleri ve bu raporun ham ölçümleri bulunuyor.”

Son cümleyi ancak dosyalar depoya gönderildikten sonra kullanın. Video bağlantısını paylaşmadan önce sesini ve görüntüsünü bir kez baştan kontrol edin.
