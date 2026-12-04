# Sunum akışı

Proje adı: **ÇOK-KRİTER SIRALAMA SORGULARINDA PERFORMANS İYİLEŞTİRMELERİ**.

## 1. Problemi anlatın

“Bir oteli hem fiyatına hem sahile uzaklığına göre seçmek istiyoruz. İki kriter de küçüldükçe daha iyidir. TOP-K, kullanıcı ağırlıklarına göre en iyi K oteli seçer. Skyline ise ağırlık istemeden, başka bir otel tarafından domine edilmeyen seçenekleri bulur.”

Örnek: A=(0.2, 0.8), B=(0.5, 0.5), C=(0.8, 0.2), D=(0.9, 0.9). A, B ve C birbirleriyle ödünleşir; hepsi Skyline içindedir. D ise diğerleri tarafından domine edilir. Eşit ağırlıklarda A, B ve C'nin puanı aynıdır; program ID ile deterministik sıra oluşturur.

## 2. Hazır raporu açın

```bash
cd "/Users/nikita/Desktop/sorting optimize"
open results/demo/report.html
```

Önce Independent dağılım ve TOP-K seçin. Süre grafiğinde tam sıralama, heap ve puan indeksini karşılaştırın. Ardından ölçütü “Sayfa okuması” yapın: heap sıralama işini azaltabilir, fakat yine tüm kayıtları okur; puan indeksi ilk K kayıtta durabilir.

Skyline seçin. BNL, D&C, M-way, B-tree ve R-tree BBS sonuçlarının aynı olduğunu gösterin. Karar uzayında sol alt sınırdaki seçenekleri inceleyin. Anticorrelated dağılıma geçin: daha büyük Skyline, budamayı zorlaştırır. Ölçümlerden hangi yöntemin bu örnekte kazandığını okuyun; her koşulda aynı yöntemin kazanacağını söylemeyin.

## 3. SQL'i canlı çalıştırın

```bash
sqlite3 -header -column results/demo/independent_20000/hotels.sqlite < sql/queries.sql
cat results/demo/independent_20000/query_plans.txt
```

“TOP-K için ORDER BY ve LIMIT, Skyline için NOT EXISTS kullandım. İndeksli ve indekssiz sorguların planlarını da kaydettim. SQL karşılaştırması SQLite'ta, anahtar-değer uygulaması gerçek Berkeley DB'de çalışır.”

## 4. Tekrar üretilebilirliği gösterin

```bash
./run_demo.sh --sizes 1000,5000 --repeats 3
```

“Önce doğruluk testleri çalışır. Sonra aynı seed ile üretilen veri bütün yöntemlere verilir. Her ölçümden sonra sonuçlar karşılaştırılır. Yeni rapor ayrı klasöre kaydedilir.”

## 5. Sonuçları savunun

- **Neden tek süre yok?** Veri boyutu, dağılım ve çıktı büyüklüğü maliyeti değiştirir. Tekrarların medyanını raporladım.
- **İndeks ücretsiz mi?** Hayır. Oluşturma süresi ve disk boyutu ayrı tabloda. Sabit ağırlıklı TOP-K indeksinin ağırlık değişince yeniden oluşturulması gerekir.
- **Gerçek disk IOPS mu?** Hayır. Berkeley DB sayfa girişlerini ve SQLite cache miss değerlerini ölçüyorum. OS cache temizlenmediği için fiziksel SSD okumaları olarak sunmuyorum.
- **R-tree nerede saklanıyor?** libspatialindex ağacı kuruyor; `IStorageManager` adaptörü düğüm baytlarını Berkeley DB kayıtlarında saklıyor. BBS, domine edilen bölgeleri okumadan eliyor.
- **BNL ve D&C tamamen disk algoritması mı?** Bu uygulamada aday penceresi ve bölümler bellekte; ilk Berkeley DB taraması süreye dahil. Diskte taşmalı pencere veya dış bölümleme uygulanmadı.
- **Güncel yöntemler nerede?** Kaynaklarıyla birlikte `docs/research.md` içinde. 2025–2026 araştırmaları ve bu projede ölçülen klasik yöntemler açıkça ayrılmıştır.

Son olarak sonuç CSV'lerini ve `answers.csv` dosyasını açarak grafiklerin gerçek ölçümlerden üretildiğini ve tam cevapların saklandığını gösterin.
