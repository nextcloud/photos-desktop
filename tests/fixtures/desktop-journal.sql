-- The sync journal of the Nextcloud desktop client (nextcloud/desktop src/common/syncjournaldb.cpp): the table
-- `metadata` as created, plus the columns updateDatabaseStructure() adds, and the fileid index.
CREATE TABLE IF NOT EXISTS metadata(phash INTEGER(8),pathlen INTEGER,path VARCHAR(4096),inode INTEGER,uid INTEGER,gid INTEGER,mode INTEGER,modtime INTEGER(8),type INTEGER,md5 VARCHAR(32),PRIMARY KEY(phash));
ALTER TABLE metadata ADD COLUMN fileid VARCHAR(128);
CREATE INDEX metadata_fileid ON metadata(fileid);
ALTER TABLE metadata ADD COLUMN remotePerm VARCHAR(128);
ALTER TABLE metadata ADD COLUMN filesize BIGINT;
ALTER TABLE metadata ADD COLUMN ignoredChildrenRemote INT;
ALTER TABLE metadata ADD COLUMN contentChecksum TEXT;
ALTER TABLE metadata ADD COLUMN contentChecksumTypeId INTEGER;
ALTER TABLE metadata ADD COLUMN e2eMangledName TEXT;
ALTER TABLE metadata ADD COLUMN isE2eEncrypted INTEGER;
ALTER TABLE metadata ADD COLUMN isShared INTEGER;
ALTER TABLE metadata ADD COLUMN lock INTEGER;
ALTER TABLE metadata ADD COLUMN isLivePhoto INTEGER;
ALTER TABLE metadata ADD COLUMN livePhotoFile TEXT;
CREATE TABLE IF NOT EXISTS version(major INTEGER(8),minor INTEGER(8),patch INTEGER(8),custom VARCHAR(256));
INSERT INTO version VALUES (3, 14, 0, '');
-- type: 0 file, 2 directory, 4 virtual file (placeholder); md5 is the ETag.
INSERT INTO metadata(phash, pathlen, path, inode, modtime, type, md5, fileid, remotePerm, filesize) VALUES
 (1, 6, 'Photos', 10, 1700000000, 2, '6560f0aa', '00000040ocinst123', 'RDNVCK', 0),
 (2, 16, 'Photos/IMG_1.jpg', 11, 1700000000, 0, 'etag1', '00000042ocinst123', 'RDNVW', 5),
 (3, 26, 'Photos/IMG_2.jpg.nextcloud', 12, 1700000000, 4, 'etag2', '00000043ocinst123', 'RDNVW', 5),
 (4, 16, 'Photos/IMG_3.jpg', 13, 1700000000, 0, 'etag3', '00000044ocinst123', 'RDNVW', 5),
 (5, 14, 'Photos/Big.jpg', 14, 1700000000, 0, 'etagbig', '123456789ocinst123', 'RDNVW', 5),
 (6, 16, 'Photos/Small.jpg', 15, 1700000000, 0, 'etagsmall', '12345678ocinst123', 'RDNVW', 5),
 (7, 21, 'Photos/Moved/IMG_9.jpg', 16, 1700000000, 0, 'etag9', '00000049ocinst123', 'RDNVW', 5);
