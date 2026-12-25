#include <gtest/gtest.h>
#include "gui/file_list_model.hpp"
#include "gui/transfer_model.hpp"

using namespace tv::gui;

TEST(GuiModelTest, FileListModelCategorization) {
    EXPECT_EQ(VaultFileListModel::categorize("mp4"), "video");
    EXPECT_EQ(VaultFileListModel::categorize(".MKV"), "video");
    EXPECT_EQ(VaultFileListModel::categorize("png"), "image");
    EXPECT_EQ(VaultFileListModel::categorize("jpg"), "image");
    EXPECT_EQ(VaultFileListModel::categorize("mp3"), "audio");
    EXPECT_EQ(VaultFileListModel::categorize("pdf"), "document");
    EXPECT_EQ(VaultFileListModel::categorize("zip"), "archive");
    EXPECT_EQ(VaultFileListModel::categorize("tar.gz"), "other"); // suffix of tar.gz is gz -> "archive" if only gz
    EXPECT_EQ(VaultFileListModel::categorize("gz"), "archive");
    EXPECT_EQ(VaultFileListModel::categorize("cpp"), "code");
    EXPECT_EQ(VaultFileListModel::categorize("xyz"), "other");
}

TEST(GuiModelTest, FileListModelFormatSize) {
    EXPECT_EQ(VaultFileListModel::formatSize(500), "500 B");
    EXPECT_EQ(VaultFileListModel::formatSize(1024), "1.00 KB");
    EXPECT_EQ(VaultFileListModel::formatSize(10 * 1024 * 1024), "10.0 MB");
    EXPECT_EQ(VaultFileListModel::formatSize(1024ULL * 1024 * 1024 * 2), "2.00 GB");
}

TEST(GuiModelTest, FileListModelFilterAndSort) {
    VaultFileListModel model;

    QList<VaultFileItem> files;
    VaultFileItem f1;
    f1.id = "1";
    f1.name = "presentation.pdf";
    f1.size = 2000;
    f1.category = "document";
    files.append(f1);

    VaultFileItem f2;
    f2.id = "2";
    f2.name = "video.mp4";
    f2.size = 50000;
    f2.category = "video";
    files.append(f2);

    VaultFileItem f3;
    f3.id = "3";
    f3.name = "archive.zip";
    f3.size = 10000;
    f3.category = "archive";
    files.append(f3);

    model.setAllFiles(files);
    EXPECT_EQ(model.rowCount(), 3);

    // Filter category
    model.setCategoryFilter("video");
    EXPECT_EQ(model.rowCount(), 1);
    EXPECT_EQ(model.data(model.index(0), VaultFileListModel::NameRole).toString(), "video.mp4");

    // Clear filter
    model.setCategoryFilter("all");
    EXPECT_EQ(model.rowCount(), 3);

    // Search filter
    model.setSearchFilter("pres");
    EXPECT_EQ(model.rowCount(), 1);
    EXPECT_EQ(model.data(model.index(0), VaultFileListModel::NameRole).toString(), "presentation.pdf");

    // Sort by size ascending
    model.setSearchFilter("");
    model.setSort("size", true);
    EXPECT_EQ(model.rowCount(), 3);
    EXPECT_EQ(model.data(model.index(0), VaultFileListModel::NameRole).toString(), "presentation.pdf");
    EXPECT_EQ(model.data(model.index(2), VaultFileListModel::NameRole).toString(), "video.mp4");

    // Sort by size descending
    model.setSort("size", false);
    EXPECT_EQ(model.data(model.index(0), VaultFileListModel::NameRole).toString(), "video.mp4");
    EXPECT_EQ(model.data(model.index(2), VaultFileListModel::NameRole).toString(), "presentation.pdf");
}

TEST(GuiModelTest, TransferModelLifecycle) {
    TransferModel model;
    EXPECT_EQ(model.activeCount(), 0);
    EXPECT_EQ(model.totalCount(), 0);

    QString id = model.addTransfer("test.bin", "/tmp/test.bin", "Upload");
    EXPECT_EQ(model.activeCount(), 1);
    EXPECT_EQ(model.totalCount(), 1);

    model.updateProgress(id, 50, 100, "5.0 MB/s", "Uploading chunk 1");
    EXPECT_DOUBLE_EQ(model.data(model.index(0), TransferModel::ProgressRole).toDouble(), 50.0);
    EXPECT_EQ(model.data(model.index(0), TransferModel::SpeedRole).toString(), "5.0 MB/s");

    model.setCompleted(id, true, "Upload complete");
    EXPECT_EQ(model.activeCount(), 0);
    EXPECT_EQ(model.data(model.index(0), TransferModel::StatusRole).toString(), "Completed");

    model.clearCompleted();
    EXPECT_EQ(model.totalCount(), 0);
}
