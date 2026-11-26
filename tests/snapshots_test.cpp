#include "snapshots.h"
#include <QTest>
#include <wayland-client-protocol.h>

class SnapshotTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void pixelsStrideOrientationAndOwnership() {
    // 2x3 image, with padding that must never become visible pixels.
    QRgb pixels[] = {qRgb(1, 0, 0), qRgb(2, 0, 0), 0,
                     qRgb(3, 0, 0), qRgb(4, 0, 0), 0,
                     qRgb(5, 0, 0), qRgb(6, 0, 0), 0};
    auto decode = [&](bool inverse, int transform) {
      return SnapshotCapture::decode(
          reinterpret_cast<uchar *>(pixels), sizeof pixels, 2, 3, 12,
          WL_SHM_FORMAT_XRGB8888, inverse, transform);
    };
    const QList<QList<int>> expected = {{1, 2, 3, 4, 5, 6}, {5, 3, 1, 6, 4, 2},
                                        {6, 5, 4, 3, 2, 1}, {2, 4, 6, 1, 3, 5},
                                        {2, 1, 4, 3, 6, 5}, {1, 3, 5, 2, 4, 6},
                                        {5, 6, 3, 4, 1, 2}, {6, 4, 2, 5, 3, 1}};
    for (int transform = 0; transform < 8; ++transform) {
      const auto image = decode(false, transform);
      QList<int> actual;
      for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
          actual << qRed(image.pixel(x, y));
      QCOMPARE(actual, expected[transform]);
    }
    QCOMPARE(decode(true, WL_OUTPUT_TRANSFORM_FLIPPED_180),
             decode(false, WL_OUTPUT_TRANSFORM_NORMAL));
    auto owned = decode(false, 0);
    pixels[0] = 0;
    QCOMPARE(qRed(owned.pixel(0, 0)), 1);
    QVERIFY(SnapshotCapture::decode(reinterpret_cast<uchar *>(pixels), 8, 2, 3,
                                    12, 1, false)
                .isNull());
    QVERIFY(SnapshotCapture::decode(reinterpret_cast<uchar *>(pixels),
                                    sizeof pixels, 2, 3, 4, 1, false)
                .isNull());
    QVERIFY(SnapshotCapture::decode(nullptr, 0, 0, 0, 0, 1, false).isNull());
    QImage large(1440, 1440, QImage::Format_RGB32);
    large.fill(Qt::red);
    QCOMPARE(SnapshotCapture::decode(large.constBits(), large.sizeInBytes(),
                                     1440, 1440, large.bytesPerLine(), 1, false)
                 .size(),
             QSize(720, 720));
  }
  void boundedCacheAndStaleRequests() {
    SnapshotCache cache;
    QImage image(4, 4, QImage::Format_RGB32);
    image.fill(Qt::red);
    for (int i = 0; i < 9; ++i)
      cache.put(QString::number(i), image);
    QVERIFY(cache.url("0").isEmpty());
    QCOMPARE(cache.images.size(), 8);
    const auto first = cache.url("6").section('/', 3);
    QVERIFY(!cache.get(first).isNull());
    cache.put("6", image);
    QVERIFY(cache.get(first).isNull());
    cache.retain({"6"});
    QCOMPARE(cache.images.size(), 1);
    // a card is at most half the screen: a full-screen picture is kept at 720 px
    QImage screen(1440, 1440, QImage::Format_RGB32);
    screen.fill(Qt::blue);
    cache.put("big", screen);
    QCOMPARE(cache.get(cache.url("big").section('/', 3)).size(), QSize(720, 720));
    cache.retain({});
    QVERIFY(cache.url("6").isEmpty());
  }
  void unavailableCaptureDoesNotBlockNavigation() {
    SnapshotCapture capture;
    int calls = 0;
    capture.capture([&](QImage image) {
      QVERIFY(image.isNull());
      ++calls;
    });
    QCOMPARE(calls, 1);
    capture.cancel();
    QTest::qWait(200);
    QCOMPARE(calls, 1);
  }
};
QTEST_GUILESS_MAIN(SnapshotTest)
#include "snapshots_test.moc"
