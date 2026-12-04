# ÇOK-KRİTER SIRALAMA SORGULARINDA PERFORMANS İYİLEŞTİRMELERİ

## Amaç ve sorgu tanımları

Bu proje, TOP-K ve Ufuk Çizgisi (Skyline) sorgularını aynı veri üzerinde çalıştırarak sorgu süresini ve veritabanı sayfa G/Ç maliyetini karşılaştırır. Uygulama C++17, Berkeley DB ve libspatialindex kullanır. SQL karşılaştırması SQLite üzerinde gerçekleştirilir.

Her kayıt, benzersiz bir kimlik ile `[0,1]` aralığına normalize edilmiş fiyat (`x`) ve sahile uzaklık (`y`) değerlerini içerir. Her iki kriterde de küçük değer tercih edilir. TOP-K, `s(p) = w × x + (1 − w) × y`, `0 ≤ w ≤ 1`, puanına göre en küçük K kaydı seçer. Eşit puanlarda kimlik sırası kullanılır. Ağırlıklar bir benchmark çalışması boyunca sabittir.

Bir `a` kaydı, `a.x ≤ b.x` ve `a.y ≤ b.y` koşullarını sağlıyor ve en az bir kriterde kesin olarak daha küçükse `b` kaydını domine eder. Skyline, başka hiçbir kayıt tarafından domine edilmeyen kayıtların kümesidir. Koordinatları aynı, kimlikleri farklı kayıtlar birbirini domine etmez; sonuçta birlikte korunur. SQLite karşılığı, domine eden bir kayıt bulunmadığını denetleyen `NOT EXISTS` sorgusudur. Bu tanım ve SQL dönüşümü [The Skyline Operator](https://db.in.tum.de/research/publications/conferences/skyline.pdf) çalışmasına dayanır.

TOP-K, kullanıcı tercihlerini ağırlıklarla belirtip sabit sayıda seçenek istediğinde uygundur. Skyline, fiyat ile konum gibi çatışan kriterlerde seçenekleri ağırlık belirlemeden daraltır; sonuç büyüklüğü önceden sabit değildir. Otel ve konut seçimi, ürün karşılaştırması ve kaynak seçimi bu yaklaşımın uygulama alanlarıdır. Örneğin ucuz ve sahile yakın oteller arasında bir oteli ancak en az aynı derecede iyi başka bir otel varsa elemek mümkündür.

## Karşılaştırılan yöntemler

| Sorgu / yöntem | Uygulamadaki yaklaşım | Maliyet ve sınır |
| --- | --- | --- |
| SQL TOP-K | Ağırlıklı ifade ile `ORDER BY`, ardından `LIMIT` | İndekssiz ve eşleşen puan indeksli erişim karşılaştırılır. |
| Berkeley DB TOP-K sıralama | Tüm kayıtları okuyup puan ve kimliğe göre sıralama | Tam tarama ve bellekte sıralama gerekir. |
| Berkeley DB TOP-K heap | Tarama sırasında en iyi K kaydı tutma | Bellek ihtiyacını azaltır; tüm kayıtlar yine okunur. |
| Berkeley DB TOP-K B-tree | Sabit puana göre hazırlanmış indeksten ilk K kaydı okuma | İndeks oluşturma maliyeti ve ek depolama vardır. |
| SQL Skyline | Korelasyonlu `NOT EXISTS` ile dominasyon denetimi | İndeksin etkisi veri dağılımına ve sorgu planına bağlıdır. |
| BNL | Berkeley DB taraması sırasında bellekte aday penceresi | Pencere skyline büyüdükçe büyüyebilir; diske taşan sınırlı pencere uygulanmaz. |
| Divide & Conquer | Veriyi okuyup bellekte iki parçaya ayırma, yerel skyline sonuçlarını birleştirme | Tam okuma ve bellek maliyeti vardır. |
| M-way Divide & Conquer | Bellekte birden fazla parçanın yerel skyline sonuçlarını birleştirme | Bu sürümde parçalar disk dosyalarına yazılmaz. |
| B-tree Skyline | `(x, y, id)` sırasındaki indeksi tarayıp ikinci kriterin en iyi değerini izleme | İki boyuta özel sıralı taramadır; genel boyutlu algoritma değildir. |
| R-tree BBS | Öncelik kuyruğu ile düğümleri gezme ve domine edilen bölgeleri budama | Kazanç, bölge örtüşmesine ve skyline büyüklüğüne bağlıdır. |

BNL, D&C ve M-way sürümleri öğretici bellek içi uyarlamalardır. Özellikle orijinal M-way yönteminin dış bellek bölümleme G/Ç davranışını yeniden üretmezler. Bu sınırlama nedeniyle sonuçlar, orijinal algoritmaların tüm disk performansı özellikleri olarak yorumlanmamalıdır. Berkeley DB'den ilk veri okuma bu yöntemlerin sorgu süresine dahildir.

BBS, [Papadias ve arkadaşlarının çalışmasındaki](https://www.cs.ucr.edu/~tsotras/cs236/W15/skyline-bbs.pdf) bölge budama yaklaşımını kullanır. libspatialindex R-tree düğümleri, özel `IStorageManager` üzerinden Berkeley DB anahtar-değer kayıtlarında saklanır. Böylece R-tree için ayrı bir bellek içi veri deposu kullanılmaz. Kütüphanenin [depolama ve sorgu stratejisi arayüzleri](https://libspatialindex.org/en/latest/overview.html) bu bütünleştirmeyi destekler.

Sabit ağırlıklı puan indeksi, keyfî yeni ağırlıkları ücretsiz desteklemez. Ağırlık değişirse indeksin yeniden hazırlanması gerekir. SQLite da ifade indeksini kullanmak için sorgudaki ifadenin indeks ifadesiyle eşleşmesini bekler; bkz. [ifade indeksleri](https://sqlite.org/expridx.html).

## Güncel araştırmalar: yalnızca literatür incelemesi

Aşağıdaki yöntemler projede uygulanmış veya ölçülmüş değildir. Klasik BNL, D&C ve BBS yöntemleri yeni araştırmalar olarak sunulmaz.

- [De Lorenzis ve Martinenghi, 2025](https://arxiv.org/abs/2501.03850): Flexible Skyline için PySpark üzerinde paralel bölümleme, ön filtreleme ve sonuç birleştirme stratejilerini araştırır. Ağırlık kısıtlarına dayalı bu sorgu, klasik Skyline'dan farklıdır; çalışma bir ön baskıdır.
- [Gao ve arkadaşları, 2025](https://link.springer.com/article/10.1007/s00778-025-00925-9): Belirsiz verilerde Restricted Skyline için uzamsal eşleme, ağaç indeksleri ve branch-and-bound yöntemleri geliştirir. Olasılıksal sonuç semantiği bu projenin kesin koordinatlı verilerinden farklıdır.
- [Torres-Avilés ve arkadaşları, 2026](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0353358): Constrained ve Enumerating Skyline sorgularını sıkıştırılmış k²-tree üzerinde, tüm veriyi açmadan hesaplar. Bellek kullanımını azaltma ve gereksiz düğüm erişimlerini önleme güncel bir optimizasyon yönüdür.

TOP-K için [Threshold Algorithm](https://www.wisdom.weizmann.ac.il/~naor/PAPERS/middle_agg.pdf), ayrı kriterlere göre sıralı erişim ve monoton puan sınırı ile erken durmayı sağlayan klasik bir araştırma temelidir. Projede bu algoritmanın uygulanmış olduğu iddia edilmez.

## Deney düzeni ve G/Ç yorumlama

Varsayılan veri büyüklükleri **1.000, 5.000 ve 20.000** kayıttır. **Independent, correlated ve anticorrelated** dağılımlar sabit **42** tohumu ile üretilir. Aynı kayıtlar tüm yöntemlere verilir. Anticorrelated verilerde kriterler çatıştığından skyline büyüyebilir; yalnızca independent veri üzerinde sonuç çıkarmak yeterli değildir.

Varsayılan sayfa boyutu **4096 bayt**, yapılandırılabilir veritabanı önbelleği hedefi **256 KiB**'dır. Her tekrarda veritabanı ortamı veya bağlantısı yeniden açılarak veritabanı önbelleği sıfırlanır. Bu işlem işletim sistemi dosya önbelleğini temizlemez. Sonuçlar, fiziksel diskin tamamen soğuk olduğu deneyler olarak sunulmaz.

Berkeley DB için [`memp_stat`](https://docs.oracle.com/database/bdb181/html/api_reference/CXX/mempstat.html) sayaçlarının sorgu öncesi ve sonrası farkları alınır: `st_page_in`, `st_page_out`, önbellek isabetleri ve kaçırmaları. SQLite için [`sqlite3_db_status`](https://sqlite.org/c3ref/c_dbstatus_options.html) sayfa önbelleği sayaçları kullanılır. Bunlar veritabanı önbelleği ile dosya katmanı arasındaki erişimleri gösterir; fiziksel SSD okuma sayısı değildir. SQLite önbellek kaçırmaları tüm geçici dosya G/Ç işlemlerini ölçmez. R-tree düğüm sayıları da Berkeley DB sayfa sayılarıyla aynı birim değildir.

Veri yükleme ve indeks oluşturma süreleri sorgu süresinden ayrı raporlanır. İndekslerin dosya boyutu ve yeniden oluşturma maliyeti dikkate alınır. Tekrarların süreleri birlikte değerlendirilir; doğruluk için TOP-K sıraları ve Skyline kimlik kümeleri karşılaştırılır. Gerçek ölçümler elde edilmeden hızlanma oranı veya bir yöntemin her koşulda üstün olduğu sonucu verilmez.
