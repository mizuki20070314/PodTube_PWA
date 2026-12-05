#!/usr/bin/env python3
"""Tests of the comment replies and the live chat of the M17 client (LÖVE 11.4 / LuaJIT).

The Lua files that ship are loaded from app/ and run as they are: core/app.lua (the screen stack and its update dispatch),
screens/replies.lua, screens/comments.lua and ui/feedlist.lua (the comment row), core/livechat.lua (the chat session),
screens/livechat.lua (the chat screen) and screens/watch.lua (the live row, and the session's life: the watch screen starts,
keeps and stops it).  LÖVE, the network, the player and the image cache are stand-ins: graphics calls draw nothing, a glyph
measures 0.55 em (ASCII) or 1 em (others), and no emoji glyph exists (as in NotoSansJP, so T.clean drops them).

The canned answers (FX below) are the server's JSON captured from the dev server and trimmed; the messages marked synthetic
are made up in the server's shape (Super Chat, Super Sticker, membership, badges, the cap and the random cases).

  python tools/test_comments_chat.py
"""
import json
import os
import random
import sys

from lupa.luajit21 import LuaRuntime

APP = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "app"))
ran, fails = [], []

FX = json.loads(r'''
{
"chat_tokens": {"tokens": {"top": "0ofMyAOEARpeQ2lrcUp3b1lWVU4xY0haYVJ5MDFhMjlmWldsWVFYVndZa1JtZUZkM0VndEhiM1JzUVRGTFMxZHZieG9UNnFqZHVRRU5DZ3RIYjNSc1FURkxTMWR2YnlBQk1BQSUzRDABggEMCAQYAiAAKAAwADgAiAEBoAHDpNKoqLyYA6gBALIBAA%3D%3D", "all": "0ofMyAOEARpeQ2lrcUp3b1lWVU4xY0haYVJ5MDFhMjlmWldsWVFYVndZa1JtZUZkM0VndEhiM1JzUVRGTFMxZHZieG9UNnFqZHVRRU5DZ3RIYjNSc1FURkxTMWR2YnlBQk1BQSUzRDABggEMCAEYAiAAKAAwADgAiAEBoAHDpNKoqLyYA6gBALIBAA%3D%3D"}},
"chat_no_tokens": {"tokens": null},
"chat_top_1": {"messages": [{"id": "ChwKGkNJR3JzTi1ndkpnREZVTG5sQWtkeUFzV2tR", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "No one got the intel? "}], "text": "No one got the intel? ", "timestampUsec": 1796473350797826, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}, {"id": "ChwKGkNNV1l1LUtndkpnREZiSWFoQVFkTGN3Mjln", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "Come on "}], "text": "Come on ", "timestampUsec": 1796473357265758, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}, {"id": "ChwKGkNPTDEzZTZndkpnREZSZ25zd0Fkb29ZMHhR", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "I have to go somewhere where they watch "}], "text": "I have to go somewhere where they watch ", "timestampUsec": 1796473382999519, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}, {"id": "ChwKGkNMX2g0UGlndkpnREZjVW5zd0FkU3l3Tjd3", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "Maybe have them even chime in a bit "}], "text": "Maybe have them even chime in a bit ", "timestampUsec": 1796473404019203, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}], "removedIds": [], "removedAuthorIds": [], "continuation": "0ofMyAObAhpeQ2lrcUp3b1lWVU4xY0haYVJ5MDFhMjlmWldsWVFYVndZa1JtZUZkM0VndEhiM1JzUVRGTFMxZHZieG9UNnFqZHVRRU5DZ3RIYjNSc1FURkxTMWR2YnlBQk1BQSUzRCjjs8v5p7yYAzAAQAJKdQgAGAAgAEoIEAAYACAAMABQ2_u9q6i8mANYA3gAogEAqgEMEAAaACIAKgQIABAAsAEAwAEAyAHb-72rqLyYA-IBDAj9k9DYBhCAgcDTAegBAPgBAIgCAJACAJoCDAj9k9DYBhCAgcDTAdgCAOICAIgDAbgDAVCxuPf5p7yYA1ibm9_ujZGYA4IBBggEGAEwAIgBAKABz5zAq6i8mAOyAQC6AQIICtAB-5PQ2AY%3D", "timeoutMs": 10000},
"chat_top_2": {"messages": [], "removedIds": [], "removedAuthorIds": [], "continuation": "0ofMyAObAhpeQ2lrcUp3b1lWVU4xY0haYVJ5MDFhMjlmWldsWVFYVndZa1JtZUZkM0VndEhiM1JzUVRGTFMxZHZieG9UNnFqZHVRRU5DZ3RIYjNSc1FURkxTMWR2YnlBQk1BQSUzRCjjs8v5p7yYAzAAQAJKdQgAGAAgAEoIEAAYACAAMABQ2_u9q6i8mANYA3gAogEAqgEMEAAaACIAKgQIABAAsAEAwAEAyAHb-72rqLyYA-IBDAj9k9DYBhCAgcDTAegBAPgBAIgCAJACAJoCDAj9k9DYBhCAgcDTAdgCAOICAIgDAbgDAVCxuPf5p7yYA1ibm9_ujZGYA4IBBggEGAEwAIgBAKAB_vDSq6i8mAOyAQC6AQIICtAB-5PQ2AY%3D", "timeoutMs": 10000},
"chat_all_1": {"messages": [{"id": "ChwKGkNJR3JzTi1ndkpnREZVTG5sQWtkeUFzV2tR", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "No one got the intel? "}], "text": "No one got the intel? ", "timestampUsec": 1796473350797826, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}, {"id": "ChwKGkNNV1l1LUtndkpnREZiSWFoQVFkTGN3Mjln", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "Come on "}], "text": "Come on ", "timestampUsec": 1796473357265758, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}, {"id": "ChwKGkNPTDEzZTZndkpnREZSZ25zd0Fkb29ZMHhR", "kind": "text", "author": "@MoodySmiles1", "authorId": "UCJukPKPnco1uDl4JKzFPN3Q", "runs": [{"text": "I have to go somewhere where they watch "}], "text": "I have to go somewhere where they watch ", "timestampUsec": 1796473382999519, "isOwner": false, "isModerator": false, "isMember": false, "isVerified": false, "amount": "", "headerColor": null, "bodyColor": null, "avatar": ""}], "removedIds": [], "removedAuthorIds": [], "continuation": "0ofMyAP5AhpeQ2lrcUp3b1lWVU4xY0haYVJ5MDFhMjlmWldsWVFYVndZa1JtZUZkM0VndEhiM1JzUVRGTFMxZHZieG9UNnFqZHVRRU5DZ3RIYjNSc1FURkxTMWR2YnlBQk1BQSUzRCjjs8v5p7yYAzAAQAJK0gEIABgAIABKCBAAGAAgADAAUNbfiK6ovJgDWAN4AKIBAKoBDBAAGgAiACoECAAQALABAMABAMgB1t-Irqi8mAPiAQwIgpTQ2AYQzpXFmwPoAQD4AQCIAgCQAgCaAgwIgpTQ2AYQzpXFmwPYAgDiAgCIAwGSA1oKHAoYVUN0QWtGbnkzTXQ4UVhYS25jVU1rYW1REGQKHAoYVUNhaENGbXFNbjBWaWN1cDUxWVI3bVp3EEsKHAoYVUNLLU5RWkhPYnNJX19LMjRfdk53U2dnEBm4AwFQsbj3-ae8mANYm5vf7o2RmAOCAQYIARgBMACIAQCgAZr9iq6ovJgDsgEAugECCArQAYCU0NgG", "timeoutMs": 10000},
"watch_live": {"videoId": "GotlA1KKWoo", "title": "CNN Headlines: 24/7 Live News", "views": "1,961 人が視聴中", "viewsShort": "", "date": "5 か月前", "description": "The most trusted name in news keeps you informed on the latest headlines from around the world.\n\nStream more on CNN with an All Access subscription: https://cnn.it/3UnfcfS\n\n#News #LiveNews #Livestream", "likeText": "2.7万", "likeCount": 27935, "channel": {"id": "UCupvZG-5ko_eiXAupbDfxWw", "name": "CNN", "handle": "/@CNN", "avatar": "https://yt3.ggpht.com/wSqAf5WdxsGsl7ZMtlyfz3qKULo_URoFjmKky0gLThm_Jtu2wsVHMu-XzGZPAb-z8zeMBYUUMYA=s88-c-k-c0x00ffffff-no-rj", "subscribers": "チャンネル登録者数 2010万人", "videoCount": ""}, "commentsToken": null, "commentCount": "", "commentSortTokens": [], "queueTitle": "", "queueIndex": 0, "queue": [], "isLive": true, "autoplay": null, "related": {"items": []}},
"watch_live_text_off": {"videoId": "GotlA1KKWoo", "title": "CNN Headlines: 24/7 Live News", "views": "1,961 人が視聴中", "viewsShort": "", "date": "5 か月前", "description": "The most trusted name in news keeps you informed on the latest headlines from around the world.\n\nStream more on CNN with an All Access subscription: https://cnn.it/3UnfcfS\n\n#News #LiveNews #Livestream", "likeText": "2.7万", "likeCount": 27935, "channel": {"id": "UCupvZG-5ko_eiXAupbDfxWw", "name": "CNN", "handle": "/@CNN", "avatar": "https://yt3.ggpht.com/wSqAf5WdxsGsl7ZMtlyfz3qKULo_URoFjmKky0gLThm_Jtu2wsVHMu-XzGZPAb-z8zeMBYUUMYA=s88-c-k-c0x00ffffff-no-rj", "subscribers": "チャンネル登録者数 2010万人", "videoCount": ""}, "commentsToken": null, "commentCount": "", "commentSortTokens": [], "queueTitle": "", "queueIndex": 0, "queue": [], "isLive": false, "autoplay": null, "related": {"items": []}},
"watch_vod": {"videoId": "dQw4w9WgXcQ", "title": "Rick Astley - Never Gonna Give You Up (Official Video) (4K Remaster)", "views": "1,843,919,422回視聴", "viewsShort": "18億回視聴", "date": "17 年前", "description": "The official video for “Never Gonna Give You Up” by Rick Astley. \n\nNever: The Autobiography 📚 OUT NOW! \nFollow this link to get your copy and listen to Rick’s ‘Never’ playlist ❤️ #RickAstleyNever\nhttps://linktr.ee/rickastleynever\n\n“Never Gonna Give You Up” was a global smash on its release in July 1987, topping the charts in 25 countries including Rick’s native UK and the US Billboard Hot 100.  It also won the Brit Award for Best single in 1988. Stock Aitken and Waterman wrote and produced the track which was the lead-off single and lead track from Rick’s debut LP “Whenever You Need Somebody”.  The album was itself a UK number one and would go on to sell over 15 million copies worldwide.\n\nThe legendary video was directed by Simon West – who later went on to make Hollywood blockbusters such as Con Air, Lara Croft – Tomb Raider and The Expendables 2.  The video passed the 1bn YouTube views milestone on 28 July 2021.\n\nSubscribe to the official Rick Astley YouTube channel: https://RickAstley.lnk.to/YTSubID\n\nFollow Rick Astley:\nFacebook: https://RickAstley.lnk.to/FBFollowID \nTwitter: https://RickAstley.lnk.to/TwitterID \nInstagram: https://RickAstley.lnk.to/InstagramID \nWebsite: https://RickAstley.lnk.to/storeID \nTikTok: https://RickAstley.lnk.to/TikTokID\n\nListen to Rick Astley:\nSpotify: https://RickAstley.lnk.to/SpotifyID \nApple Music: https://RickAstley.lnk.to/AppleMusicID \nAmazon Music: https://RickAstley.lnk.to/AmazonMusicID \nDeezer: https://RickAstley.lnk.to/DeezerID \n\nLyrics:\nWe’re no strangers to love\nYou know the rules and so do I\nA full commitment’s what I’m thinking of\nYou wouldn’t get this from any other guy\n\nI just wanna tell you how I’m feeling\nGotta make you understand\n\nNever gonna give you up\nNever gonna let you down\nNever gonna run around and desert you\nNever gonna make you cry\nNever gonna say goodbye\nNever gonna tell a lie and hurt you\n\nWe’ve known each other for so long\nYour heart’s been aching but you’re too shy to say it\nInside we both know what’s been going on\nWe know the game and we’re gonna play it\n\nAnd if you ask me how I’m feeling\nDon’t tell me you’re too blind to see\n\nNever gonna give you up\nNever gonna let you down\nNever gonna run around and desert you\nNever gonna make you cry\nNever gonna say goodbye\nNever gonna tell a lie and hurt you\n\n#RickAstley #NeverGonnaGiveYouUp #WheneverYouNeedSomebody #OfficialMusicVideo", "likeText": "1952万", "likeCount": 19529317, "channel": {"id": "UCuAXFkgsw1L7xaCfnd5JJOw", "name": "Rick Astley", "handle": "/@RickAstleyYT", "avatar": "https://yt3.ggpht.com/_ShEGOdg-t5YGJse14Ooq6FYBZqX_QSlhaTNjG06miYusm5lWm1UroLyVxnYtahADfRTVLtuVQ=s88-c-k-c0x00ffffff-no-rj", "subscribers": "チャンネル登録者数 456万人", "videoCount": ""}, "commentsToken": "Eg0SC2RRdzR3OVdnWGNRGAYyGCIUIgtkUXc0dzlXZ1hjUTAAeALwAwEwAQ%3D%3D", "commentCount": "246万", "commentSortTokens": [{"title": "人気順", "token": "Eg0SC2RRdzR3OVdnWGNRGAYyOyIUIgtkUXc0dzlXZ1hjUTAAeALwAwEwAUIhZW5nYWdlbWVudC1wYW5lbC1jb21tZW50cy1zZWN0aW9u"}, {"title": "新しい順", "token": "Eg0SC2RRdzR3OVdnWGNRGAYyOyIUIgtkUXc0dzlXZ1hjUTABeALwAwEwAUIhZW5nYWdlbWVudC1wYW5lbC1jb21tZW50cy1zZWN0aW9u"}], "queueTitle": "", "queueIndex": 0, "queue": [], "isLive": false, "autoplay": null, "related": {"items": []}},
"comments_page": {"comments": [{"id": "UgwPwTibxdgqCHZxktd4AaABAg", "author": "@bdr8823", "authorId": "UCdi6tGxvFvTRGe-7dAn7m7w", "text": "My algebra teacher said that this was a link to the test answers", "published": "7 年前", "likes": "7.4万", "replyCount": 743, "repliesToken": "wgNKCgtkUXc0dzlXZ1hjURoaVWd3UHdUaWJ4ZGdxQ0haeGt0ZDRBYUFCQWcgAFoYVUN1QVhGa2dzdzFMN3hhQ2ZuZDVKSk93qgECCAE%3D", "isOwner": false, "isPinned": false, "isReply": false, "avatar": ""}, {"id": "Ugxzbv_ZeZXNRcfwsSF4AaABAg", "author": "@candycake9531", "authorId": "UCNLgzvqrGzFi5SEAbVkFchg", "text": "Is everyone going to ignore the fact that Rick Astley looks like a twelve year old boy but has a uniquely deep voice?", "published": "7 年前", "likes": "29万", "replyCount": 744, "repliesToken": "wgNKCgtkUXc0dzlXZ1hjURoaVWd4emJ2X1plWlhOUmNmd3NTRjRBYUFCQWcgAFoYVUN1QVhGa2dzdzFMN3hhQ2ZuZDVKSk93qgECCAE%3D", "isOwner": false, "isPinned": false, "isReply": false, "avatar": ""}, {"id": "UgyaEE4RK3LmE06FeJp4AaABAg", "author": "@hengchuanzhang9299", "authorId": "UC8Gqkqhw4HbrmQB411SxMDg", "text": "My professor sent us this link as the \"final exam key\"........", "published": "7 年前", "likes": "41万", "replyCount": 962, "repliesToken": "wgNKCgtkUXc0dzlXZ1hjURoaVWd5YUVFNFJLM0xtRTA2RmVKcDRBYUFCQWcgAFoYVUN1QVhGa2dzdzFMN3hhQ2ZuZDVKSk93qgECCAE%3D", "isOwner": false, "isPinned": false, "isReply": false, "avatar": ""}, {"id": "UgwNw_b_TqOv9_U1eK94AaABAg", "author": "@Prongssxx", "authorId": "UC_Pb4WPwtxlFhDhoRbrINPw", "text": "I just got rickrolled by arthur hill in 2026", "published": "2 日前", "likes": "258", "replyCount": 18, "repliesToken": "wgNKCgtkUXc0dzlXZ1hjURoaVWd3TndfYl9UcU92OV9VMWVLOTRBYUFCQWcgAFoYVUN1QVhGa2dzdzFMN3hhQ2ZuZDVKSk93qgECCAE%3D", "isOwner": false, "isPinned": false, "isReply": false, "avatar": ""}, {"id": "SYN-NOREPLIES", "author": "@noreplies", "authorId": "UCdi6tGxvFvTRGe-7dAn7m7w", "text": "no replies here", "published": "7 年前", "likes": "7.4万", "replyCount": 0, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": false, "avatar": ""}, {"id": "SYN-NOTOKEN", "author": "@counted", "authorId": "UCdi6tGxvFvTRGe-7dAn7m7w", "text": "counts replies but no token", "published": "7 年前", "likes": "7.4万", "replyCount": 5, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": false, "avatar": ""}], "continuation": "Eg0SC2RRdzR3OVdnWGNRGAYy8AIK1gJnZXRfcmFua2VkX3N0cmVhbXMtLUNxY0JDSUFFRlJlMzBUZ2FuQUVLbHdFSTJGOFFnQVFZQnlLTUFmc2otQjBnbk9zQjJnMXYyemlwaXgyaDd3OXpWVjF4ejFSbjUybnZzZWp0VDNCNFpMdjhTZnVZREMxQkNVSmdFX09TMlNPeXR0VkhsU0V0R1hWY2hxbVNLMXhvU3p2TThqTXNGMC1Jc0FvaUtzTUtNSFVDSWpIN1hrYmVZdnBNUk1OUkJvM1N3SFNFTmxLTXpFMlFQTTJyQjR4T0d3eWR0VWFQVDE1X2xRWW8xQ2tpbFliNEtCZHFNTTRIRUJRU0JRaUdJQmdBRWdVSXFDQVlBQklGQ0lnZ0dBQVNCUWlISUJnQUVnVUl3Q0FZQUJJRkNJa2dHQUFTQndpRklCQUVHQUVTQlFpN0lCZ0FFZ2NJaENBUUVCZ0JVQUJZQVEiESILZFF3NHc5V2dYY1EwAHgBKBQwAQ%3D%3D", "totalText": "", "sortTokens": []},
"replies_first": {"comments": [{"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA91oB43ovJuV", "author": "@dyanguz4099", "authorId": "UCdhlyVsV2845nu0Fx9d69vQ", "text": "Nice 👌", "published": "7 年前", "likes": "1.5万", "replyCount": 1, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA91yze6BNmYW", "author": "@context67", "authorId": "UCtoF14a43RJUvswiAGj-eXg", "text": "Nice", "published": "7 年前", "likes": "1.1万", "replyCount": 10, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA929G-qC6oWd", "author": "@alexandradacool", "authorId": "UCH2b4-UaoU7dipT5X15zD_g", "text": "Oof", "published": "7 年前", "likes": "8338", "replyCount": 6, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA92FYrqsRxiJ", "author": "@pengu1n711", "authorId": "UCWRPgPZO-r-SICpI_bddVTA", "text": "Nice", "published": "6 年前", "likes": "7250", "replyCount": 2, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}], "continuation": "4qmFsgL-ARIdRkVjb21tZW50X3dhdGNoX3JlcGxpZXNfcGFuZWwa3AFxZ05YQ2xOblpYUmZZMjl0YldWdWRGOTNhWFJvWDNKbGNHeHBaWE5mYzNSeVpXRnRMUzFEWjJkSlowRlJWa1kzWmxKUFFrbEdRMHRCWjBkQlJXbEVaMjlOUTB0aVRHbDJSVVpGVFdwSmVEWnpRMVZCUWxsQlVTZ0t3Z05JQ2d0a1VYYzBkemxYWjFoalVSb2FWV2Q1WVVWRk5GSkxNMHh0UlRBMlJtVktjRFJCWVVGQ1FXZGFHRlZEZFVGWVJtdG5jM2N4VERkNFlVTm1ibVExU2twUGQ2b0JBZ2dC"},
"replies_next": {"comments": [{"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA93wjjTkcSo7", "author": "@m.t-thoughts8919", "authorId": "UC9s51Unn-40geCC6emdDPww", "text": "You got hard rick rolled. Lmfao!🤣", "published": "6 年前", "likes": "1009", "replyCount": 0, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA93x4wEwRBN8", "author": "@caninelupus8369", "authorId": "UCIJ9IFOVkBz9MDH0qA5joBw", "text": "Good professor then.", "published": "6 年前", "likes": "702", "replyCount": 1, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgyaEE4RK3LmE06FeJp4AaABAg.91bmow5-ynA93xaqNxqRdA", "author": "@evqa06", "authorId": "UCafxnIf-f53Y2TBtKsmQHXA", "text": "EvilMrCheesy lmao", "published": "6 年前", "likes": "320", "replyCount": 1, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}], "continuation": "4qmFsgL-ARIdRkVjb21tZW50X3dhdGNoX3JlcGxpZXNfcGFuZWwa3AFxZ05YQ2xOblpYUmZZMjl0YldWdWRGOTNhWFJvWDNKbGNHeHBaWE5mYzNSeVpXRnRMUzFEWjJkSlowRlJWa1kzWmxKUFFrbEdRMHRCWjBkQlJXbEVaMjlOUTA0eVVISjJSVVpGVG1wU2JTMXpRMVZCUWxsQlVTZ1N3Z05JQ2d0a1VYYzBkemxYWjFoalVSb2FWV2Q1WVVWRk5GSkxNMHh0UlRBMlJtVktjRFJCWVVGQ1FXZGFHRlZEZFVGWVJtdG5jM2N4VERkNFlVTm1ibVExU2twUGQ2b0JBZ2dC"},
"replies_last": {"comments": [{"id": "UgwZCKudcnx5ryQ0-Vt4AaABAg.Adk_ovm3VCyAdkl4oRxUls", "author": "@Super_twingaming2617-Super", "authorId": "UCV1yK8oabp_jDmPckHwejtA", "text": "never gonna give you up", "published": "7 日前", "likes": "3", "replyCount": 0, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgwZCKudcnx5ryQ0-Vt4AaABAg.Adk_ovm3VCyAdl3i1bztq7", "author": "@ElectroWaveAI", "authorId": "UCL0OXR-JUAjj2J5n9B1dp7g", "text": "Hey", "published": "6 日前", "likes": "1", "replyCount": 0, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}, {"id": "UgwZCKudcnx5ryQ0-Vt4AaABAg.Adk_ovm3VCyAdl4KO10B3S", "author": "@TishaWishaHeheBlue", "authorId": "UC9scHpxvSLGUa1WGmqIr4NA", "text": "never gonna give you up", "published": "6 日前", "likes": "2", "replyCount": 0, "repliesToken": null, "isOwner": false, "isPinned": false, "isReply": true, "avatar": ""}], "continuation": null},
"replies_empty": {"comments": [], "continuation": null}
}
''')

VID = FX["watch_live"]["videoId"]
VOD = FX["watch_vod"]["videoId"]
OTHER = "OTHERVIDEO1"
TOP_TOKEN = FX["chat_tokens"]["tokens"]["top"]
ALL_TOKEN = FX["chat_tokens"]["tokens"]["all"]
TEMPLATE = FX["chat_top_1"]["messages"][0]
THREAD = FX["comments_page"]["comments"][2]        # 962 replies, real token
ROW_WITH = FX["comments_page"]["comments"][0]      # 743 replies, real token
VIDEO_LIVE = {"id": VID, "title": "CNN Headlines: 24/7 Live News", "channelName": "CNN", "channelId": "UCupvZG-5ko_eiXAupbDfxWw",
              "views": "", "published": "", "duration": "", "isLive": True}
VIDEO_VOD = {"id": VOD, "title": "Never Gonna Give You Up", "channelName": "Rick", "channelId": "UCuAXFkgsw1L7xaCfnd5JJOw",
             "views": "", "published": "", "duration": "", "isLive": False}
VIDEO_OTHER = {"id": OTHER, "title": "Another video", "channelName": "Other", "channelId": "UCother",
               "views": "", "published": "", "duration": "", "isLive": False}

HARNESS = r'''
NOW = 100.0
REQS = {}
ROOT = { name = "root" }
local noop = function() end
local function open_table(t) return setmetatable(t, { __index = function() return noop end }) end
local function stub(name, t) package.preload[name] = function() return t end end

-- utf8: LÖVE has one, LuaJIT does not (lib/util.lua and ui/text.lua use it)
package.preload["utf8"] = function()
  local u = {}
  local function decode(s, i)
    local b = s:byte(i)
    if not b then return nil, i end
    if b < 0x80 then return b, i + 1 end
    local n, cp
    if b >= 0xF0 then n, cp = 3, b % 8
    elseif b >= 0xE0 then n, cp = 2, b % 16
    elseif b >= 0xC0 then n, cp = 1, b % 32
    else return 0xFFFD, i + 1 end
    for k = 1, n do cp = cp * 64 + ((s:byte(i + k) or 0x80) - 0x80) end
    return cp, i + n + 1
  end
  function u.codes(s)
    return function(str, pos)
      local nx
      if pos == 0 then nx = 1 else local _, p = decode(str, pos); nx = p end
      if nx > #str then return nil end
      local cp = decode(str, nx)
      return nx, cp
    end, s, 0
  end
  function u.char(...)
    local out = {}
    for i = 1, select("#", ...) do
      local cp = select(i, ...)
      if cp < 0x80 then out[#out + 1] = string.char(cp)
      elseif cp < 0x800 then out[#out + 1] = string.char(0xC0 + math.floor(cp / 64), 0x80 + cp % 64)
      elseif cp < 0x10000 then out[#out + 1] = string.char(0xE0 + math.floor(cp / 4096), 0x80 + math.floor(cp / 64) % 64, 0x80 + cp % 64)
      else out[#out + 1] = string.char(0xF0 + math.floor(cp / 262144), 0x80 + math.floor(cp / 4096) % 64, 0x80 + math.floor(cp / 64) % 64, 0x80 + cp % 64) end
    end
    return table.concat(out)
  end
  function u.len(s)
    local n, i = 0, 1
    while i <= #s do local _, nx = decode(s, i); i = nx; n = n + 1 end
    return n
  end
  function u.offset(s, n)
    if n < 1 then return nil end
    local pos, count = 1, 1
    while count < n do
      if pos > #s then return nil end
      local _, nx = decode(s, pos)
      pos = nx
      count = count + 1
    end
    if pos > #s + 1 then return nil end
    return pos
  end
  function u.codepoint(s, i) return (decode(s, i or 1)) end
  return u
end
local utf8 = require("utf8")

-- fonts: ASCII is narrower; the wrap is by glyph; no emoji glyph (T.clean drops those)
local function cp_w(cp, size) if cp < 128 then return size * 0.55 end return size end
local function text_w(s, size)
  local w = 0
  for _, cp in utf8.codes(s) do w = w + cp_w(cp, size) end
  return w
end
local function wrap(s, size, maxw)
  local lines, cur, cw = {}, {}, 0
  for _, cp in utf8.codes(s) do
    if cp == 10 then lines[#lines + 1] = table.concat(cur); cur = {}; cw = 0
    else
      local w = cp_w(cp, size)
      if cw + w > maxw and #cur > 0 then lines[#lines + 1] = table.concat(cur); cur = {}; cw = 0 end
      cur[#cur + 1] = utf8.char(cp); cw = cw + w
    end
  end
  lines[#lines + 1] = table.concat(cur)
  return lines
end
local Font = {}
Font.__index = Font
function Font:setFilter() end
function Font:getWidth(s) return text_w(tostring(s), self.size) end
function Font:getHeight() return self.size * 1.3 end
function Font:getWrap(s, maxw)
  local lines = wrap(tostring(s), self.size, maxw)
  local mw = 0
  for _, l in ipairs(lines) do local w = text_w(l, self.size); if w > mw then mw = w end end
  return mw, lines
end
function Font:hasGlyphs(s)
  for _, cp in utf8.codes(s) do if cp >= 0x1F000 then return false end end
  return true
end
local Text = {}
Text.__index = Text
function Text:add() end
local Image = {}
Image.__index = Image
function Image:getDimensions() return 512, 512 end
function Image:getWidth() return 512 end
function Image:getHeight() return 512 end
function Image:setFilter() end
function Image:setWrap() end

love = {
  graphics = open_table({
    newFont = function(_, size) return setmetatable({ size = size or 12 }, Font) end,
    newText = function() return setmetatable({}, Text) end,
    newImage = function() return setmetatable({}, Image) end,
    newQuad = function() return {} end,
    newShader = function() return open_table({}) end,
    getWidth = function() return 480 end,
    getHeight = function() return 272 end,
  }),
  timer = open_table({ getTime = function() return NOW end }),
  filesystem = open_table({ newFileData = function(p) return { path = p } end }),
}

stub("core.log", open_table({}))
stub("core.img", open_table({ get = function() return nil end, begin_frame = noop,
  avatar_url = function(u) if type(u) == "string" and u ~= "" then return u end return nil end }))
stub("core.store", open_table({ get = function() return nil end, is_japanese = function() return true end }))
stub("core.account", open_table({}))
stub("core.nav", open_table({}))
stub("core.input", open_table({ is_down = function() return false end }))
stub("ui.mini", { draw = noop, inset = function() return 30 end, visible = function() return false end })
stub("ui.hud", open_table({}))
stub("player.engine", open_table({}))
stub("player.chapters", open_table({ parse = function() return {} end, current = function() return nil end }))
stub("player.storyboard", open_table({ new = function() return {} end }))

-- the network: a request is recorded and answered by the test, in the order the test chooses
local Net = {}
local function record(method, route, params, body, cb)
  REQS[#REQS + 1] = { method = method, route = route, params = params, body = body, cb = cb, done = false }
  return #REQS
end
function Net.get(route, params, cb) return record("GET", route, params, nil, cb) end
function Net.post(route, body, cb) return record("POST", route, nil, body, cb) end
function Net.cancel() end
function Net.configured() return true end
stub("core.net", Net)

-- the player: the fields the screens read; the test sets `info` (the play answer) and `state`
PLAYER = {
  current = nil, info = nil, state = "idle", error_message = nil, playlist_id = nil,
  up_next = {}, chapters = {}, subs = { tracks = {} }, shows_stats = false, loops = false,
  speed = 1, max_height = 360, sleep_ends_at = 0, sleep_at_end = false, sync_fixes = 0,
}
function PLAYER.play(v) PLAYER.current = v; PLAYER.info = nil; PLAYER.state = "loading" end
for _, name in ipairs({ "resume", "stop", "toggle", "skip", "seek", "retry", "play_next", "play_previous",
  "update_metadata", "adopt_queue", "disable_captions", "select_audio", "select_caption", "set_max_height",
  "set_sleep_timer", "set_speed", "update" }) do
  PLAYER[name] = noop
end
function PLAYER.position() return 0 end
function PLAYER.is_live() return PLAYER.live == true end
function PLAYER.duration() return 0 end
function PLAYER.has_next() return false end
function PLAYER.has_previous() return false end
function PLAYER.caption_at() return nil end
function PLAYER.pending_seek() return nil end
function PLAYER.preferred_caption() return nil end
stub("player.player", PLAYER)

local json = require("lib.json")
App = require("core.app")   -- the real screen stack, input dispatch and update loop

-- the test side
function now() return NOW end
function set_now(t) NOW = t end
function reset()
  REQS = {}
  App.stack = { ROOT }
  App.focus = "content"
  App.sheet = nil
  App.dirty = false
  PLAYER.current, PLAYER.info, PLAYER.state = nil, nil, "idle"
  NOW = 100.0
end
function stack_names()
  local t = {}
  for i, s in ipairs(App.stack) do t[i] = tostring(s.name) end
  return table.concat(t, ",")
end
function push(s) return App.push(s) end
function tick(dt) App.update(dt) end
function press(act) App.action(act, "press") end
function set_watch_mode(w, m) w:set_mode(m) end
function draw_app() App.draw() end
function push_dummy() App.push({ name = "dummy" }) end
function set_play(text)
  if text then PLAYER.info = json.decode(text) else PLAYER.info = nil end
end

-- requests: find the oldest pending one on a route, or the newest
function find(route)
  for i, r in ipairs(REQS) do
    if not r.done and (route == nil or r.route == route) then return i end
  end
  return nil
end
function find_last(route)
  local hit = nil
  for i, r in ipairs(REQS) do
    if not r.done and (route == nil or r.route == route) then hit = i end
  end
  return hit
end
function pending()
  local n = 0
  for _, r in ipairs(REQS) do if not r.done then n = n + 1 end end
  return n
end
function req_token(i)
  local r = REQS[i]
  if r.body and r.body.token ~= nil then return r.body.token end
  if r.params and r.params.v ~= nil then return r.params.v end
  return nil
end
function req_first(i) return REQS[i].body and REQS[i].body.first end
function answer_json(i, text)
  local r = REQS[i]
  r.done = true
  r.cb(nil, json.decode(text))
end
function answer_err(i, status)
  local r = REQS[i]
  r.done = true
  r.cb({ code = "http", message = "HTTP " .. status, status = status })
end

-- watch screen
function open_watch(text)
  local w = require("screens.watch").new(json.decode(text), {})
  App.push(w)
  return w
end
function load_other(w, text) w:load_content(json.decode(text)) end
function row_h(w, name)
  for _, r in ipairs(w.pre) do
    if r.name == name then
      if type(r.h) == "function" then return r.h(r, 480) end
      return r.h
    end
  end
  return -1
end
function select_custom(w, name)
  for i, r in ipairs(w.list.rows) do
    if r.it.type == "custom" and r.it.c.name == name then w.list.sel = i; return i end
  end
  return -1
end

-- comments screen and its rows
function comments_screen(text) return require("screens.comments").new("TOKEN", {}, "", json.decode(text), nil) end
function comment_rows(C) C:draw(); return C.list.rows end
function set_sel(X, i) X.list.sel = i end
function comment_sel(C) return C.list.sel end

-- replies screen
function new_replies(text) return require("screens.replies").new(json.decode(text)) end
function replies_state(R)
  R:draw()
  local kinds = {}
  for i, r in ipairs(R.list.rows) do kinds[i] = tostring(r.it.kind or r.it.type) end
  return { kinds = table.concat(kinds, ","), count = R.count, cont = R.feed.continuation or "",
    failed = R.failed ~= nil, foot = R:foot_kind() or "-", loaded = R.loaded }
end
function select_last(R) R:draw(); R.list.sel = #R.list.rows end
function feed_set_items(R, text) R.feed:set_page(json.decode(text)) end

-- the chat session
function new_chat(vid) return require("core.livechat").new(vid) end
function chat_start(s) s:start() end
function chat_stop(s) s:stop() end
function chat_update(s) s:update() end
function chat_set_mode(s, m) s:set_mode(m) end
function chat_retry(s) s:retry() end
function chat_set_shown(s, on) s:set_shown(on) end
function chat_info(s)
  return { state = s.state, mode = s.mode, n = #s.messages, token = s.token or "", due = s.due, shown = s.shown,
    failures = s.failures, busy = s.busy, stopped = s.stopped, needs_tokens = s.needs_tokens, server_ms = s.server_ms }
end
function status_key(s) return s:status_key() end
function delay_of(s, ms, shown) s.server_ms = ms; s.shown = shown; return s:delay() end
function set_chat(s, text, state)
  s.messages = json.decode(text)
  if state then s.state = state end
end
function set_chat_state(s, st) s.state = st end
function ids(s)
  local t = {}
  for i, m in ipairs(s.messages) do t[i] = tostring(m.id) end
  return table.concat(t, ",")
end
function plain_json(text, empty) return require("core.livechat").plain(json.decode(text), empty) end

-- the chat screen
function new_chat_screen(s) return require("screens.livechat").new(s) end
function lc_state(LC)
  LC:draw()
  return { follow = LC.follow, scroll = LC.scroll, total = LC.total, rows = #LC.rows }
end
function top_row(LC)
  LC:draw()
  for _, r in ipairs(LC.rows) do
    if r.y + r.h > LC.scroll then return tostring(r.m.id), LC.scroll - r.y end
  end
  return "", 0
end
'''

lua = LuaRuntime(unpack_returned_tuples=True)
lua.execute('package.path = "%s/?.lua;" .. package.path' % APP.replace("\\", "/"))
lua.execute(HARNESS)
G = lua.globals()
PLAYER = G.PLAYER


def check(name, ok, detail=""):
    ran.append(name)
    print("%-104s %s%s" % (name, "ok  " if ok else "FAIL", "" if ok or detail == "" else "  (%s)" % (detail,)))
    if not ok:
        fails.append(name)


def section(title):
    print("\n== %s ==" % title)


def J(obj):
    return json.dumps(obj, ensure_ascii=False)


def synth(mid, author="viewer", text="hello", **kw):
    """a chat message in the server's shape, made up for the cases the captures do not have"""
    m = dict(TEMPLATE)
    m.update(id=mid, author=author, authorId="UCsyn-" + mid, text=text, runs=[{"text": text}] if text else [], avatar="")
    m.update(kw)
    return m


def play_info(vid, live_now=None, **extra):
    """the answer of the play request (player/player.lua's info): isLiveNow decides, when it is there"""
    d = {"videoId": vid, "title": "x", "isLive": True, "duration": 0.0, "sid": "", "hls": True}
    if live_now is not None:
        d["isLiveNow"] = live_now
    d.update(extra)
    return J(d)


def draw_ok():
    try:
        G.draw_app()
        return True, ""
    except Exception as e:  # a Lua error while drawing
        return False, str(e).splitlines()[0][:200]


def random_message(rnd, batch, j):
    kind = rnd.choice(["text", "text", "superChat", "superSticker", "membership"])
    text = rnd.choice(["", "a", "猫" * 200, "word " * 80, "line\nbreak", "🙏🏽 emoji only"])
    m = synth("R%d-%d" % (batch, j), author=rnd.choice(["", "x" * 60, "名前", "Alice"]), text=text, kind=kind)
    if rnd.random() < 0.8:
        m["runs"] = [{"text": text}]
    else:
        m["runs"] = []
    if rnd.random() < 0.3:
        m["isOwner"] = True
    if rnd.random() < 0.3:
        m["isModerator"] = True
    if rnd.random() < 0.3:
        m["isMember"] = True
    if kind in ("superChat", "superSticker"):
        m["amount"] = rnd.choice(["", "¥100", "¥1,000"])
        m["headerColor"] = rnd.choice([None, "#ff0000", "#123", "not-a-colour", 7])
        m["bodyColor"] = rnd.choice([None, "#00ff00", "#0f0f0f", "#ABCDEF"])
    return m


def random_comment(rnd, batch, j):
    return {"id": "RC%d-%d" % (batch, j), "author": rnd.choice(["", "@x", "名前"]),
            "text": rnd.choice(["", "a", "猫" * 150, "word " * 60]), "replyCount": rnd.choice([0, 1, 5]),
            "repliesToken": rnd.choice([None, "tok"]), "isOwner": rnd.random() < 0.2}


def sec_replies():
    section("replies (screens/replies.lua)")
    n1, n2, n3 = (len(FX[k]["comments"]) for k in ("replies_first", "replies_next", "replies_last"))
    G.reset()
    R = G.new_replies(J(THREAD))
    G.push(R)
    i = G.find("replies")
    check("replies: the first page is asked with the comment's replies token and first = true",
          i is not None and G.req_token(i) == THREAD["repliesToken"] and G.req_first(i) is True)
    G.answer_json(i, J(FX["replies_first"]))
    st = G.replies_state(R)
    check("replies: the comment comes first, its replies follow indented", st["kinds"] == "parent" + ",reply" * n1, st["kinds"])
    check("replies: the first page's continuation is kept and nothing failed",
          st["cont"] == FX["replies_first"]["continuation"] and not st["failed"] and st["foot"] == "-")
    G.select_last(R)
    G.tick(1 / 60)
    i = G.find("replies")
    check("replies: nearing the end asks the next page with the continuation (first = false)",
          i is not None and G.req_token(i) == FX["replies_first"]["continuation"] and G.req_first(i) is False)
    G.answer_json(i, J(FX["replies_next"]))
    st = G.replies_state(R)
    check("replies: the next page's replies follow the ones before", st["count"] == n1 + n2, st["count"])
    G.select_last(R)
    G.tick(1 / 60)
    G.answer_json(G.find("replies"), J(FX["replies_last"]))
    G.select_last(R)
    G.tick(1 / 60)
    st = G.replies_state(R)
    check("replies: the last page has no continuation and nothing more is asked",
          st["count"] == n1 + n2 + n3 and st["cont"] == "" and G.find("replies") is None)

    G.reset()
    R = G.new_replies(J(THREAD))
    G.push(R)
    G.answer_err(G.find("replies"), 502)
    st = G.replies_state(R)
    check("replies: a failed first page keeps the comment and shows the line that asks again",
          st["failed"] and st["foot"] == "failed" and st["kinds"] == "parent" and st["count"] == 0)
    G.press("a")
    i = G.find("replies")
    check("replies: A asks the first page again", i is not None and G.req_first(i) is True)
    G.answer_json(i, J(FX["replies_first"]))
    st = G.replies_state(R)
    check("replies: after the retry the replies are shown and the line is gone", st["count"] == n1 and not st["failed"] and st["foot"] == "-")
    G.select_last(R)
    G.tick(1 / 60)
    G.answer_err(G.find("replies"), 500)
    st = G.replies_state(R)
    check("replies: a failed next page keeps the replies already shown", st["failed"] and st["count"] == n1)
    G.press("a")
    i = G.find("replies")
    check("replies: A asks the same continuation again",
          i is not None and G.req_token(i) == FX["replies_first"]["continuation"] and G.req_first(i) is False)
    G.answer_json(i, J(FX["replies_next"]))
    st = G.replies_state(R)
    check("replies: the retried page is added", st["count"] == n1 + n2 and not st["failed"])

    G.reset()
    R = G.new_replies(J(THREAD))
    G.push(R)
    G.answer_json(G.find("replies"), J(FX["replies_empty"]))
    st = G.replies_state(R)
    check("replies: no reply says so and the comment stays alone", st["count"] == 0 and st["foot"] == "none" and st["kinds"] == "parent")

    G.reset()
    R = G.new_replies(J(THREAD))
    G.push(R)
    ok, err = draw_ok()
    check("replies: draws while the first page loads", ok, err)
    G.answer_err(G.find("replies"), 502)
    ok, err = draw_ok()
    check("replies: draws in the failed state", ok, err)
    G.press("b")
    check("replies: B goes back, the replies screen is popped", G.stack_names() == "root")


def sec_comments():
    section("comments (screens/comments.lua, the comment row in ui/feedlist.lua)")
    G.reset()
    C = G.comments_screen(J(FX["comments_page"]))
    G.push(C)
    rows = G.comment_rows(C)
    r_with, r_without, r_notoken = rows[1], rows[5], rows[6]
    check("comment row: a comment with replies has the replies line (14 px more)",
          abs(r_with["h"] - (r_with["block"]["h"] + 50)) < 1e-6, r_with["h"])
    check("comment row: a comment without replies keeps the height it had before",
          abs(r_without["h"] - (r_without["block"]["h"] + 36)) < 1e-6, r_without["h"])
    check("comment row: a comment that counts replies but has no token has no replies line",
          abs(r_notoken["h"] - (r_notoken["block"]["h"] + 36)) < 1e-6, r_notoken["h"])

    G.set_sel(C, 5)
    G.press("a")
    check("comments: A on a comment without replies opens nothing",
          G.stack_names() == "root,comments" and G.find("replies") is None)
    G.set_sel(C, 6)
    G.press("a")
    check("comments: A on a comment that counts replies without a token opens nothing",
          G.stack_names() == "root,comments" and G.find("replies") is None)
    G.set_sel(C, 1)
    G.press("a")
    i = G.find("replies")
    check("comments: A on a comment with replies opens its replies over the list",
          G.stack_names() == "root,comments,replies" and i is not None and G.req_token(i) == ROW_WITH["repliesToken"]
          and G.req_first(i) is True)
    G.answer_json(i, J(FX["replies_first"]))
    G.press("b")
    check("comments: B returns to the comments, which keep their place",
          G.stack_names() == "root,comments" and G.comment_sel(C) == 1, G.comment_sel(C))
    ok, err = draw_ok()
    check("comments: draws with the replies lines", ok, err)


def sec_chat_session():
    section("live chat session (core/livechat.lua)")
    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    i = G.find("livechat/info")
    check("chat: starting reads the chat tokens of this video", i is not None and G.req_token(i) == VID)
    G.answer_json(i, J(FX["chat_tokens"]))
    i = G.find("livechat")
    check("chat: the first poll asks with the Top chat token", i is not None and G.req_token(i) == TOP_TOKEN)
    G.answer_json(i, J(FX["chat_top_1"]))
    st = G.chat_info(s)
    check("chat: the messages of the poll are kept and the chat is live",
          st["state"] == "live" and st["n"] == len(FX["chat_top_1"]["messages"]), st["state"])
    t0 = G.now()
    check("chat: not on screen, the next poll is due after 8 s", st["due"] is not None and abs(st["due"] - (t0 + 8.0)) < 1e-6, st["due"])
    G.set_now(t0 + 7.9)
    G.chat_update(s)
    check("chat: nothing is asked before the wait is over", G.find("livechat") is None)
    G.set_now(t0 + 8.0)
    G.chat_update(s)
    i = G.find("livechat")
    check("chat: the next poll is asked with the continuation of the last one",
          i is not None and G.req_token(i) == FX["chat_top_1"]["continuation"])

    G.reset()
    s = G.new_chat(VID)
    cases = [(10000, False, 8000), (10000, True, 3000), (2000, False, 2000), (2000, True, 2000), (500, False, 1500),
             (500, True, 1500), (None, False, 8000), (None, True, 3000), (60000, False, 8000), (60000, True, 3000)]
    bad = [(ms, shown, want, G.delay_of(s, ms, shown)) for ms, shown, want in cases
           if G.delay_of(s, ms, shown) != want]
    check("chat: the wait is the server's, kept within 1.5 to 10 s, then at most 3 s on screen or 8 s off it", not bad, bad)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    t0 = G.now()
    G.set_now(t0 + 1.0)
    G.chat_set_shown(s, True)
    st = G.chat_info(s)
    check("chat: showing the chat measures the wait again (3 s from now)",
          st["due"] is not None and abs(st["due"] - (t0 + 4.0)) < 1e-6, st["due"])

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    p1 = FX["chat_top_1"]["messages"]
    p2 = FX["chat_top_2"]["messages"][:3]
    gone_id, gone_author = p1[1]["id"], p1[2]["authorId"]
    expected = [m["id"] for m in p1 if m["id"] != gone_id and m["authorId"] != gone_author]
    expected += [m["id"] for m in p2 if m["id"] not in expected]
    G.set_now(G.now() + 8.0)
    G.chat_update(s)
    G.answer_json(G.find("livechat"), J({"messages": p2, "removedIds": [gone_id], "removedAuthorIds": [gone_author],
                                         "continuation": "CONT-2", "timeoutMs": 10000}))
    check("chat: removedIds and removedAuthorIds take their messages away, the new ones are added",
          G.ids(s) == ",".join(expected), G.ids(s))

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    for k in range(3):
        page = {"messages": [synth("K%d-%d" % (k, j)) for j in range(100)], "removedIds": [], "removedAuthorIds": [],
                "continuation": "CONT-K%d" % k, "timeoutMs": 10000}
        G.answer_json(G.find("livechat"), J(page))
        G.set_now(G.now() + 8.0)
        G.chat_update(s)
    st = G.chat_info(s)
    kept = G.ids(s).split(",")
    check("chat: at most 250 messages are kept, the oldest go first",
          st["n"] == 250 and kept[0] == "K0-50" and kept[-1] == "K2-99", (st["n"], kept[0], kept[-1]))

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J({"messages": p1[:1], "removedIds": [], "removedAuthorIds": [], "continuation": None,
                                         "timeoutMs": 10000}))
    check("chat: no continuation: the chat has ended", G.chat_info(s)["state"] == "ended")
    G.set_now(G.now() + 100.0)
    G.chat_update(s)
    check("chat: an ended chat asks nothing more", G.find("livechat") is None)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    t0 = G.now()
    G.answer_err(G.find("livechat"), 502)
    st = G.chat_info(s)
    check("chat: a failed poll reads the tokens again, 2 s later",
          st["failures"] == 1 and st["needs_tokens"] and st["due"] is not None and abs(st["due"] - (t0 + 2.0)) < 1e-6)
    G.set_now(t0 + 2.0)
    G.chat_update(s)
    G.answer_err(G.find("livechat/info"), 500)
    st = G.chat_info(s)
    check("chat: the second failure waits 4 s (2 s times the failures)",
          st["failures"] == 2 and st["due"] is not None and abs(st["due"] - (t0 + 6.0)) < 1e-6, st["due"])
    G.set_now(t0 + 6.0)
    G.chat_update(s)
    G.answer_err(G.find("livechat/info"), 500)
    st = G.chat_info(s)
    check("chat: three failures in a row: failed, and nothing is asked", st["state"] == "failed" and st["due"] is None and G.pending() == 0)
    G.set_now(t0 + 600.0)
    G.chat_update(s)
    check("chat: a failed chat waits for A (no request of its own)", G.pending() == 0)
    G.chat_retry(s)
    check("chat: a retry reads the tokens again", G.chat_info(s)["state"] == "loading" and G.find("livechat/info") is not None)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    top_poll = G.find("livechat")
    G.chat_set_mode(s, "all")
    all_poll = G.find_last("livechat")
    check("chat: Live chat asks its own token right away",
          all_poll is not None and G.req_token(all_poll) == ALL_TOKEN and G.chat_info(s)["mode"] == "all")
    G.answer_json(top_poll, J(FX["chat_top_1"]))
    check("chat: an answer of the old mode is dropped", G.chat_info(s)["n"] == 0 and G.chat_info(s)["state"] == "loading")
    G.answer_json(all_poll, J(FX["chat_all_1"]))
    check("chat: the Live chat messages come in, in Live chat mode",
          G.chat_info(s)["n"] == len(FX["chat_all_1"]["messages"]) and G.chat_info(s)["mode"] == "all")

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    no_all = {"tokens": {"top": TOP_TOKEN, "all": None}}
    G.answer_json(G.find("livechat/info"), J(no_all))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    G.chat_set_mode(s, "all")
    G.answer_json(G.find("livechat/info"), J(no_all))
    i = G.find("livechat")
    check("chat: without a Live chat token the chat stays in Top chat",
          G.chat_info(s)["mode"] == "top" and i is not None and G.req_token(i) == TOP_TOKEN)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_no_tokens"]))
    check("chat: no chat for this video: unavailable, nothing is asked", G.chat_info(s)["state"] == "unavailable" and G.pending() == 0)
    G.chat_set_mode(s, "all")
    check("chat: unavailable does not switch the mode", G.chat_info(s)["mode"] == "top" and G.pending() == 0)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    i = G.find("livechat/info")
    G.chat_stop(s)
    G.answer_json(i, J(FX["chat_tokens"]))
    G.set_now(G.now() + 60.0)
    G.chat_update(s)
    st = G.chat_info(s)
    check("chat: stopped: the answer on its way is dropped and nothing is asked", G.pending() == 0 and st["n"] == 0 and st["stopped"] is True)

    G.reset()
    s = G.new_chat(VID)
    keys = {}
    for state in ("loading", "unavailable", "failed", "ended", "live"):
        G.set_chat_state(s, state)
        keys[state] = G.status_key(s)
    check("chat: the line for each state while there is no message",
          keys == {"loading": "livechat.loading", "unavailable": "livechat.unavailable", "failed": "livechat.failed",
                   "ended": "livechat.ended", "live": "livechat.empty"}, keys)
    G.set_chat(s, J([synth("ONE")]), "live")
    check("chat: a message to show means no status line", G.status_key(s) is None)
    check("chat: a message is one line of its runs, an emoji by its shortcut",
          G.plain_json(J({"runs": [{"text": "a"}, {"emoji": ":x:"}]}), "S") == "a:x:")
    check("chat: a Super Sticker without text says the sticker line",
          G.plain_json(J({"kind": "superSticker", "runs": [], "text": ""}), "STICKER") == "STICKER")


def sec_chat_screen():
    section("live chat screen (screens/livechat.lua)")
    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    lines = [synth("L%d" % j, text="line %d" % j) for j in range(30)]
    G.answer_json(G.find("livechat"), J({"messages": lines, "removedIds": [], "removedAuthorIds": [], "continuation": "CONT-L",
                                         "timeoutMs": 10000}))
    LC = G.new_chat_screen(s)
    G.push(LC)
    check("chat screen: opening it tells the session it is shown", G.chat_info(s)["shown"] is True)
    st = G.lc_state(LC)
    check("chat screen: following, the newest message is at the bottom", st["follow"] is True and st["scroll"] > 0)
    G.press("up")
    check("chat screen: up stops following the newest message", G.lc_state(LC)["follow"] is False)
    for _ in range(40):
        G.press("down")
    check("chat screen: scrolling down to the bottom starts following again", G.lc_state(LC)["follow"] is True)
    G.press("up")
    G.press("start")
    check("chat screen: START goes back to the newest message", G.lc_state(LC)["follow"] is True)
    G.press("l2")
    check("chat screen: L2 pages up and stops following", G.lc_state(LC)["follow"] is False)
    G.press("b")
    check("chat screen: B goes back, and the session is no longer shown",
          G.stack_names() == "root" and G.chat_info(s)["shown"] is False)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    G.push(G.new_chat_screen(s))
    G.press("x")
    i = G.find_last("livechat")
    check("chat screen: X switches to Live chat and asks its token",
          G.chat_info(s)["mode"] == "all" and i is not None and G.req_token(i) == ALL_TOKEN)
    G.answer_json(i, J(FX["chat_all_1"]))
    G.press("x")
    check("chat screen: X again switches back to Top chat", G.chat_info(s)["mode"] == "top")

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J({"tokens": {"top": TOP_TOKEN, "all": None}}))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    G.push(G.new_chat_screen(s))
    G.press("x")
    check("chat screen: without a Live chat token, X does nothing", G.chat_info(s)["mode"] == "top" and G.find("livechat") is None)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_err(G.find("livechat"), 502)
    G.set_now(G.now() + 2.0)
    G.chat_update(s)
    G.answer_err(G.find("livechat/info"), 500)
    G.set_now(G.now() + 4.0)
    G.chat_update(s)
    G.answer_err(G.find("livechat/info"), 500)
    check("chat screen: the chat failed (three times in a row)", G.chat_info(s)["state"] == "failed")
    G.push(G.new_chat_screen(s))
    G.press("a")
    check("chat screen: A asks again after the chat failed",
          G.chat_info(s)["state"] == "loading" and G.find("livechat/info") is not None)

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J({"messages": [synth("S%d" % j) for j in range(10)], "removedIds": [],
                                         "removedAuthorIds": [], "continuation": "CONT-S", "timeoutMs": 10000}))
    LC = G.new_chat_screen(s)
    G.push(LC)
    G.chat_stop(s)
    G.tick(1 / 60)
    check("chat screen: the stream went off air, so the screen closes", G.stack_names() == "root")

    G.reset()
    s = G.new_chat(VID)
    G.chat_start(s)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    msgs = [synth("A%d" % j, text="row %d" % j) for j in range(1, 41)]
    G.answer_json(G.find("livechat"), J({"messages": msgs, "removedIds": [], "removedAuthorIds": [], "continuation": "CONT-A",
                                         "timeoutMs": 10000}))
    LC = G.new_chat_screen(s)
    G.push(LC)
    G.lc_state(LC)
    for _ in range(4):
        G.press("up")
    anchor, off = G.top_row(LC)
    G.set_now(G.now() + 3.0)
    G.chat_update(s)
    G.answer_json(G.find("livechat"), J({"messages": [], "removedIds": ["A%d" % j for j in range(1, 6)], "removedAuthorIds": [],
                                         "continuation": "CONT-A2", "timeoutMs": 10000}))
    anchor2, off2 = G.top_row(LC)
    check("chat screen: scrolled up, the message at the top stays in place when older ones go",
          anchor2 == anchor and abs(off2 - off) < 0.01, (anchor, anchor2, off, off2))


def sec_watch():
    section("the watch screen: the live row and the chat's life (screens/watch.lua)")
    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    i = G.find("watch")
    check("watch: the watch info of the video is asked", i is not None and G.req_token(i) == VID)
    G.answer_json(i, J(FX["watch_live"]))
    check("watch: a video on air (its watch page says so) starts the live chat",
          w["chat"] is not None and G.find("livechat/info") is not None)
    check("watch: the live row is as tall as the comments row (54 px)", G.row_h(w, "comments") == 54)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    ok, err = draw_ok()
    check("watch: the watch page draws with the live row", ok, err)
    G.set_watch_mode(w, "details")
    draw_ok()
    idx = G.select_custom(w, "comments")
    check("watch: the live row is in the list", idx > 0, idx)
    G.press("a")
    check("watch: A on the live row opens the live chat screen", G.stack_names() == "root,watch,livechat")
    G.press("b")
    check("watch: B closes the chat screen, and the watch screen is on top", G.stack_names() == "root,watch")
    ok, err = draw_ok()
    check("watch: the details layout draws the live row", ok, err)
    G.press("b")
    check("watch: B on the watch page leaves it, so its live chat stops (current behaviour; the mini player has no tick yet)",
          G.stack_names() == "root" and w["chat"] is None)

    G.reset()
    w = G.open_watch(J(VIDEO_VOD))
    G.answer_json(G.find("watch"), J(FX["watch_vod"]))
    check("watch: a video on demand has no live chat", w["chat"] is None and G.find("livechat/info") is None)
    G.answer_json(G.find("comments"), J(FX["comments_page"]))
    G.set_watch_mode(w, "details")
    draw_ok()
    G.select_custom(w, "comments")
    G.press("a")
    check("watch: A on the comments row opens the comments", G.stack_names() == "root,watch,comments")
    G.press("b")

    # the same row changes with the on-air state: the comments row of a video that goes on air becomes the live chat row
    G.set_play(play_info(VOD, True))
    G.tick(1 / 60)
    check("watch: play info says this video is on air: the comments row becomes the live chat row", w["chat"] is not None)
    draw_ok()
    G.select_custom(w, "comments")
    G.press("a")
    check("watch: on air, A on that row opens the live chat, not the comments", G.stack_names() == "root,watch,livechat")
    G.press("b")
    G.set_play(play_info(VOD, False))
    G.tick(1 / 60)
    check("watch: off air again: the row is the comments row, and A opens the comments", w["chat"] is None)
    draw_ok()
    G.select_custom(w, "comments")
    G.press("a")
    check("watch: back to the comments after the chat stopped", G.stack_names() == "root,watch,comments")
    G.press("b")

    # the play answer arrives after the watch info (the coordinator's case)
    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    G.answer_json(G.find("watch"), J(FX["watch_live_text_off"]))
    check("watch: the watch page says off air, so there is no chat", w["chat"] is None and G.row_h(w, "comments") == 0)
    G.set_play(play_info(VID, True))
    G.tick(1 / 60)
    check("watch: play info for this video arrives with isLiveNow true after the watch info: the chat starts",
          w["chat"] is not None and G.find("livechat/info") is not None)
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.set_play(play_info(VID, False))
    G.tick(1 / 60)
    check("watch: play info for this video arrives with isLiveNow false after the chat started: the chat stops",
          w["chat"] is None and G.row_h(w, "comments") == 0)
    G.set_play(play_info(VID, True))
    G.tick(1 / 60)
    check("watch: isLiveNow true again: a new chat for the video", w["chat"] is not None)

    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    G.answer_json(G.find("watch"), J(FX["watch_live"]))
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    G.set_play(play_info(OTHER, False))
    G.tick(1 / 60)
    check("watch: play info of another video is ignored, the chat of this one runs", w["chat"] is not None and w["chat"]["videoId"] == VID)
    G.set_play(play_info(VID, False))
    G.tick(1 / 60)
    check("watch: play info of this video with isLiveNow false decides over the watch page: the chat stops", w["chat"] is None)
    G.set_play(play_info(VID, True))
    G.tick(1 / 60)
    check("watch: play info of this video with isLiveNow true: the chat runs", w["chat"] is not None)

    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    G.answer_json(G.find("watch"), J(FX["watch_live_text_off"]))
    G.set_play(play_info(VID))
    G.tick(1 / 60)
    check("watch: play info without isLiveNow leaves the watch page's answer standing (off air: no chat)", w["chat"] is None)
    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    G.answer_json(G.find("watch"), J(FX["watch_live"]))
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    G.set_play(play_info(VID))
    G.tick(1 / 60)
    check("watch: play info without isLiveNow leaves the watch page's answer standing (on air: the chat runs)", w["chat"] is not None)

    # the player's state does not matter while the stream is on air
    for st in ("paused", "failed", "ended", "buffering", "loading"):
        PLAYER["state"] = st
        G.tick(1 / 60)
        if w["chat"] is None:
            break
    check("watch: paused, failed, ended, buffering or loading does not stop the chat", w["chat"] is not None)
    PLAYER["state"] = "playing"
    G.set_watch_mode(w, "details")
    G.tick(1 / 60)
    check("watch: the details layout keeps the chat running", w["chat"] is not None)
    G.set_watch_mode(w, "full")
    G.tick(1 / 60)
    check("watch: the full screen keeps the chat running", w["chat"] is not None)

    # the screens on top of the watch screen: the watch screen is ticked (update_always), so the chat keeps polling
    G.push_dummy()
    check("watch: a screen over the watch page (the mini player is shown): the chat is still there", w["chat"] is not None)
    G.set_now(G.now() + 8.0)
    G.tick(1 / 60)
    check("watch: under another screen the chat still polls", G.find("livechat") is not None)
    G.press("b")
    G.push(G.new_chat_screen(w["chat"]))
    G.set_now(G.now() + 3.0)
    G.tick(1 / 60)
    check("watch: with the chat screen on top the chat polls every 3 s", G.find("livechat") is not None and G.stack_names() == "root,watch,livechat")
    G.set_play(play_info(VID, False))
    G.tick(1 / 60)
    check("watch: off air with the chat screen on top: the chat screen closes and the chat stops",
          G.stack_names() == "root,watch" and w["chat"] is None)

    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    G.answer_json(G.find("watch"), J(FX["watch_live"]))
    G.answer_json(G.find("livechat/info"), J(FX["chat_tokens"]))
    G.answer_json(G.find("livechat"), J(FX["chat_top_1"]))
    G.load_other(w, J(VIDEO_OTHER))
    check("watch: another video loads, the chat of this video stops", w["chat"] is None)

    G.reset()
    w = G.open_watch(J(VIDEO_LIVE))
    G.answer_json(G.find("watch"), J(FX["watch_live"]))
    G.answer_json(G.find("livechat/info"), J({"tokens": None}))
    ok, err = draw_ok()
    check("watch: a live video without a chat draws its row (unavailable line)", ok and w["chat"] is not None
          and G.chat_info(w["chat"])["state"] == "unavailable", err)


def sec_draw():
    section("draw with realistic and odd data (no Lua error)")
    G.reset()
    rich = [
        synth("D1", author="ねこ", text="ねこ🙏🏽 猫が好きです", isOwner=True),
        synth("D2", author="Bob", text="a" * 40 + " " + "長い文章" * 60, isModerator=True),
        synth("D3", author="Carol", text="", runs=[{"emoji": ":elbowcough:"}], isMember=True),
        synth("D4", author="Dave", text="thanks!", kind="superChat", amount="¥500", headerColor="#1e88e5", bodyColor="#00e5ff"),
        synth("D5", author="Eve", text="dark", kind="superChat", amount="¥1,000", headerColor="#ffd600", bodyColor="#0f0f0f"),
        synth("D6", author="Frank", text="", kind="superSticker", amount="¥200", bodyColor="#ff8000", runs=[]),
        synth("D7", author="Grace", text="Welcome to the membership", kind="membership", isMember=True),
        synth("D8", author="", text="", runs=[]),
        synth("D9", author="Hana", text="bad colour", kind="superChat", amount="", headerColor="not-a-colour", bodyColor=None),
    ]
    s = G.new_chat(VID)
    G.set_chat(s, J(rich), "live")
    G.push(G.new_chat_screen(s))
    ok, err = draw_ok()
    check("chat screen draws: Super Chats, a sticker, badges, emoji, odd colours", ok, err)
    G.press("up")
    ok, err = draw_ok()
    check("chat screen draws scrolled up, with the jump line", ok, err)
    for state in ("loading", "unavailable", "failed", "ended", "live"):
        G.set_chat(s, J([]) if state in ("loading", "unavailable", "failed") else J(rich), state)
        ok, err = draw_ok()
        check("chat screen draws in the %s state" % state, ok, err)
    rnd = random.Random(7)
    bad = []
    for batch in range(40):
        msgs = [random_message(rnd, batch, j) for j in range(rnd.randint(1, 30))]
        G.set_chat(s, J(msgs), rnd.choice(["live", "ended", "failed"]))
        ok, err = draw_ok()
        if not ok:
            bad.append(err)
    check("random chat data draws without an error (40 batches)", not bad, bad[:1])
    G.press("b")

    G.reset()
    R = G.new_replies(J(THREAD))
    G.push(R)
    bad = []
    for batch in range(20):
        items = [{"type": "comment", "comment": THREAD, "kind": "parent"}]
        items += [{"type": "comment", "comment": random_comment(rnd, batch, j), "kind": "reply"} for j in range(rnd.randint(1, 15))]
        G.feed_set_items(R, J({"items": items}))
        ok, err = draw_ok()
        if not ok:
            bad.append(err)
    check("random replies draw without an error (20 batches)", not bad, bad[:1])


if __name__ == "__main__":
    for fn in (sec_replies, sec_comments, sec_chat_session, sec_chat_screen, sec_watch, sec_draw):
        try:
            fn()
        except Exception as e:  # a Lua error in one section fails that section; the others still run
            check("%s: runs without a Lua error" % fn.__name__, False, str(e).splitlines()[0][:200])
    print("\n%d checks, %d failed" % (len(ran), len(fails)))
    if fails:
        print("FAILED: " + ", ".join(fails))
        sys.exit(1)
    print("ALL OK")
